module;
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <cfgmgr32.h>
#include <dinput.h>
#include <bluetoothapis.h>
#include <hidsdi.h>

#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "cfgmgr32.lib")

module controllers;

static std::string narrow(const wchar_t *text)
{
    int size = WideCharToMultiByte(CP_ACP, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return "";
    }
    std::string result(size, '\0');
    WideCharToMultiByte(CP_ACP, 0, text, -1, result.data(), size, nullptr, nullptr);
    result.pop_back(); //the terminator
    return result;
}

static bool is_hex(std::string_view text)
{
    return std::ranges::all_of(text, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

c_controllers::c_controllers()
{
    if (FAILED(DirectInput8Create(GetModuleHandle(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W,
                                  (void **)&direct_input, nullptr))) {
        direct_input = nullptr;
        return;
    }
    CM_NOTIFY_FILTER filter = {};
    filter.cbSize = sizeof(filter);
    filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
    HidD_GetHidGuid(&filter.u.DeviceInterface.ClassGuid);
    if (CM_Register_Notification(&filter, this, on_device_change, &notification) != CR_SUCCESS) {
        notification = nullptr;
    }
    thread = std::jthread([this](std::stop_token stop) { run(stop); });
}

c_controllers::~c_controllers()
{
    if (notification) {
        CM_Unregister_Notification(notification); //waits for on_device_change to return
    }
    if (thread.joinable()) {
        thread.request_stop();
        thread.join();
    }
    if (results) {
        for (auto &f : *results) {
            f.device->Release();
        }
    }
    for (auto &c : controllers) {
        disconnect(c);
    }
    if (direct_input) {
        direct_input->Release();
    }
}

DWORD CALLBACK c_controllers::on_device_change(HCMNOTIFICATION, void *context, CM_NOTIFY_ACTION action,
                                               CM_NOTIFY_EVENT_DATA *, DWORD)
{
    if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL) {
        ((c_controllers *)context)->request_search();
    }
    return ERROR_SUCCESS;
}

void c_controllers::request_search()
{
    {
        std::lock_guard lock(mutex);
        search_requested = true;
    }
    wake.notify_one();
}

void c_controllers::run(std::stop_token stop)
{
    //DirectInput can take a while to list a controller after Windows reports it, so look more than once
    static constexpr std::chrono::milliseconds delays[] = {std::chrono::milliseconds(300),
                                                           std::chrono::milliseconds(2000),
                                                           std::chrono::milliseconds(5000)};
    find_controllers();
    size_t step = std::size(delays);
    while (!stop.stop_requested()) {
        {
            std::unique_lock lock(mutex);
            auto requested = [this] { return search_requested; };
            bool restart = step == std::size(delays) ? wake.wait(lock, stop, requested)
                                                     : wake.wait_for(lock, stop, delays[step], requested);
            if (stop.stop_requested()) {
                return;
            }
            if (restart) {
                search_requested = false;
                step = 0;
                continue;
            }
        }
        find_controllers();
        step++;
    }
}

void c_controllers::find_controllers()
{
    struct s_context
    {
        c_controllers *self;
        std::vector<s_found> found;
    } context = {this, {}};
    direct_input->EnumDevices(
        DI8DEVCLASS_GAMECTRL,
        [](const DIDEVICEINSTANCEW *instance, void *p) -> BOOL {
            auto &c = *(s_context *)p;
            if (auto f = c.self->open(*instance)) {
                c.found.push_back(std::move(*f));
            }
            return DIENUM_CONTINUE;
        },
        &context, DIEDFL_ATTACHEDONLY);
    std::ranges::sort(context.found, {}, &s_found::path);

    std::lock_guard lock(mutex);
    if (results) {
        for (auto &f : *results) {
            f.device->Release();
        }
    }
    results = std::move(context.found);
}

//ready to be acquired, which is left to connect since it may already be in use
std::optional<c_controllers::s_found> c_controllers::open(const DIDEVICEINSTANCEW &instance)
{
    IDirectInputDevice8W *device;
    if (FAILED(direct_input->CreateDevice(instance.guidInstance, &device, nullptr))) {
        return std::nullopt;
    }
    DIPROPRANGE range = {};
    range.diph = {sizeof(range), sizeof(DIPROPHEADER), 0, DIPH_DEVICE};
    range.lMin = 0;
    range.lMax = 65535;
    DIPROPGUIDANDPATH path = {};
    path.diph = {sizeof(path), sizeof(DIPROPHEADER), 0, DIPH_DEVICE};
    //input is ignored elsewhere when the window doesn't have focus
    if (FAILED(device->SetDataFormat(&c_dfDIJoystick)) ||
        FAILED(device->SetCooperativeLevel(nullptr, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE)) ||
        FAILED(device->GetProperty(DIPROP_GUIDANDPATH, &path.diph))) {
        device->Release();
        return std::nullopt;
    }
    device->SetProperty(DIPROP_RANGE, &range.diph); //fails if it has no axes

    s_found found = {.path = path.wszPath, .device = device};
    for (auto &c : found.path) {
        c = (wchar_t)std::towlower(c);
    }

    std::string serial;
    HANDLE file = CreateFileW(path.wszPath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        wchar_t text[127] = {}; //the longest a USB string can be, with a terminator
        if (HidD_GetSerialNumberString(file, text, sizeof(text) - sizeof(wchar_t))) {
            for (wchar_t *c = text; *c; c++) {
                if ((*c >= L'0' && *c <= L'9') || (*c >= L'a' && *c <= L'z')) {
                    serial += (char)*c;
                }
                else if (*c >= L'A' && *c <= L'Z') {
                    serial += (char)(*c - L'A' + 'a');
                }
            }
        }
        CloseHandle(file);
    }
    //the vendor and product are in a HID device's product GUID
    found.id = std::format("{:04x}-{:04x}", LOWORD(instance.guidProduct.Data1), HIWORD(instance.guidProduct.Data1));
    //some controllers have a serial number that's all zeros, which is the same as not having one
    if (serial.find_first_not_of('0') != std::string::npos) {
        found.id += "-" + serial;
    }
    //DirectInput's name for a Bluetooth controller can be as vague as Wireless Gamepad
    found.name = get_bluetooth_name(found.id);
    if (found.name.empty()) {
        found.name = narrow(instance.tszProductName);
    }
    return found;
}

void c_controllers::poll()
{
    std::optional<std::vector<s_found>> found;
    //if the thread has the lock, pick them up next time rather than waiting
    if (std::unique_lock lock(mutex, std::try_to_lock); lock) {
        found.swap(results);
    }
    if (found) {
        connect(*found);
    }
    for (auto &c : controllers) {
        if (c.device && !read(c)) {
            disconnect(c);
            //in case it's still there
            request_search();
        }
    }
}

void c_controllers::connect(std::vector<s_found> &found)
{
    auto was_at = [](const s_controller &c, const s_found &f) {
        return c.path == f.path && (c.id == f.id || c.id.starts_with(f.id + "-"));
    };
    for (auto &f : found) {
        //one that's been here before keeps its ID, so identical controllers don't swap when one reconnects
        auto before = std::ranges::find_if(controllers, [&](const s_controller &c) { return was_at(c, f); });
        int index = before != controllers.end() ? (int)(before - controllers.begin()) : -1;
        for (int n = 1; index < 0; n++) {
            int i = get_index(n == 1 ? f.id : f.id + "-" + std::to_string(n));
            bool taken = controllers[i].device ||
                         std::ranges::any_of(found, [&](const s_found &f2) { return was_at(controllers[i], f2); });
            if (!taken) {
                index = i;
            }
        }
        auto &c = controllers[index];
        if (c.device) {
            f.device->Release();
            continue;
        }
        c.device = f.device;
        c.path = f.path;
        c.name = f.name;
        const DWORD axes[] = {DIJOFS_X, DIJOFS_Y, DIJOFS_Z};
        for (int i = 0; i < 3; i++) {
            DIDEVICEOBJECTINSTANCEW object = {};
            object.dwSize = sizeof(object);
            c.has_axis[i] = SUCCEEDED(c.device->GetObjectInfo(&object, axes[i], DIPH_BYOFFSET));
        }
        if (!read(c)) {
            disconnect(c);
        }
    }
}

bool c_controllers::read(s_controller &controller)
{
    DIJOYSTATE js;
    controller.device->Poll();
    if (FAILED(controller.device->GetDeviceState(sizeof(js), &js))) {
        //not acquired yet, or it was lost
        if (FAILED(controller.device->Acquire())) {
            return false;
        }
        controller.device->Poll();
        if (FAILED(controller.device->GetDeviceState(sizeof(js), &js))) {
            return false;
        }
    }
    auto &s = controller.state;
    s.buttons = 0;
    for (int i = 0; i < 32; i++) {
        if (js.rgbButtons[i] & 0x80) {
            s.buttons |= 1u << i;
        }
    }
    //an axis it doesn't have reads as 0, which would be all the way to one side
    const LONG axes[] = {js.lX, js.lY, js.lZ};
    for (int i = 0; i < 3; i++) {
        s.axes[i] = controller.has_axis[i] ? (int)axes[i] : center;
    }
    s.pov = LOWORD(js.rgdwPOV[0]) == 0xFFFF ? -1 : (int)js.rgdwPOV[0];
    return true;
}

void c_controllers::disconnect(s_controller &controller)
{
    if (controller.device) {
        controller.device->Unacquire();
        controller.device->Release();
        controller.device = nullptr;
    }
    controller.state = {};
}

int c_controllers::get_index(const std::string &id)
{
    auto c = std::ranges::find(controllers, id, &s_controller::id);
    if (c != controllers.end()) {
        return (int)(c - controllers.begin());
    }
    if (id.size() < 9 || id[4] != '-' || !is_hex(std::string_view(id).substr(0, 4)) ||
        !is_hex(std::string_view(id).substr(5, 4)) || (id.size() > 9 && id[9] != '-')) {
        return -1;
    }
    controllers.push_back({.id = id});
    return (int)controllers.size() - 1;
}

const std::string &c_controllers::get_name(int index)
{
    auto &c = controllers[index];
    if (c.name.empty()) {
        //an assignment for a controller that hasn't been connected since nemulator started
        c.name = get_bluetooth_name(c.id);
        if (c.name.empty()) {
            c.name = get_registered_name(c.id);
        }
        if (c.name.empty()) {
            c.name = "Controller";
        }
    }
    return c.name;
}

//the name Windows shows for a paired controller, connected or not, or an empty string if it isn't one
std::string c_controllers::get_bluetooth_name(const std::string &id)
{
    if (id.size() != 22 || !is_hex(std::string_view(id).substr(10))) {
        return "";
    }
    //not linked to, so that nemulator still runs if Windows was installed without Bluetooth support
    static auto get_info = [] {
        HMODULE dll = LoadLibraryExA("BluetoothApis.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return dll ? (decltype(&BluetoothGetDeviceInfo))GetProcAddress(dll, "BluetoothGetDeviceInfo") : nullptr;
    }();
    BLUETOOTH_DEVICE_INFO info = {};
    info.dwSize = sizeof(info);
    info.Address.ullLong = std::stoull(id.substr(10), nullptr, 16);
    if (!get_info || get_info(nullptr, &info) != ERROR_SUCCESS) {
        return "";
    }
    return narrow(info.szName);
}

//the name Windows saved for a model of controller the last time one was connected
std::string c_controllers::get_registered_name(const std::string &id)
{
    std::string key = "System\\CurrentControlSet\\Control\\MediaProperties\\PrivateProperties\\Joystick\\OEM\\VID_" +
                      id.substr(0, 4) + "&PID_" + id.substr(5, 4);
    char name[256] = {};
    DWORD size = sizeof(name);
    if (RegGetValueA(HKEY_CURRENT_USER, key.c_str(), "OEMName", RRF_RT_REG_SZ, nullptr, name, &size) != ERROR_SUCCESS) {
        return "";
    }
    return name;
}
