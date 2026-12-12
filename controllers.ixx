module;
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <cfgmgr32.h>
#include <dinput.h>

export module controllers;
import nemulator.std;

//game controllers, read through DirectInput.  Each has an ID that stays the same however many are connected
//and in whatever order, so assignments can be saved with it:
//
//  vendor-product-serial, e.g., 057e-2007-0123456789ab.  A Bluetooth controller's serial is its address
//  vendor-product, if it doesn't have a serial number, e.g., 045e-028e
//
//Controllers that would share an ID (the same model, without serial numbers) have -2, -3, etc. added.
//
//An index, used everywhere else, stands for an ID until nemulator exits, whether or not its controller is
//connected.  Finding controllers takes too long to do during a frame, so a thread does it whenever Windows
//reports that a device has come or gone.
export class c_controllers
{
  public:
    c_controllers();
    ~c_controllers();

    struct s_state
    {
        uint32_t buttons = 0; //bit 0 = the first button
        int axes[3] = {center, center, center}; //x, y, z, from 0 to 65535
        int pov = -1; //100ths of degrees clockwise from up, -1 = centered
    };

    //picks up controllers that have been found, and reads the ones that are connected
    void poll();
    //the index for an ID, whether or not it's connected, or -1 if it isn't one, e.g., none
    int get_index(const std::string &id);
    int count() { return (int)controllers.size(); }
    const std::string &get_id(int index) { return controllers[index].id; }
    const std::string &get_name(int index);
    bool is_connected(int index) { return controllers[index].device != nullptr; }
    //nothing is pressed on a controller that isn't connected
    const s_state &get_state(int index) { return controllers[index].state; }

  private:
    static constexpr int center = 32768;
    struct s_controller
    {
        std::string id;
        std::string name; //empty until it's needed
        std::wstring path; //where it was last connected
        IDirectInputDevice8W *device = nullptr; //null if it isn't connected
        bool has_axis[3] = {};
        s_state state;
    };
    struct s_found
    {
        std::string id; //without -2, etc.
        std::string name;
        std::wstring path;
        IDirectInputDevice8W *device;
    };

    bool read(s_controller &controller);
    void disconnect(s_controller &controller);
    void connect(std::vector<s_found> &found);
    static std::string get_bluetooth_name(const std::string &id);
    static std::string get_registered_name(const std::string &id);

    //on the thread
    void run(std::stop_token stop);
    void find_controllers();
    std::optional<s_found> open(const DIDEVICEINSTANCEW &instance);

    void request_search();
    static DWORD CALLBACK on_device_change(HCMNOTIFICATION notification, void *context, CM_NOTIFY_ACTION action,
                                           CM_NOTIFY_EVENT_DATA *data, DWORD size);

    std::vector<s_controller> controllers;

    IDirectInput8W *direct_input = nullptr;
    HCMNOTIFICATION notification = nullptr;
    std::mutex mutex; //for the rest of these, shared with the thread
    std::condition_variable_any wake;
    bool search_requested = false;
    std::optional<std::vector<s_found>> results; //sorted by path, until poll picks them up
    std::jthread thread;
};
