module;
#ifndef _WIN32_WINNT
#define _WIN32_WINNT _WIN32_WINNT_WIN10
#endif

#ifndef _WIN64
#error This application requires x64 compilation
#endif

#define WIN32_LEAN_AND_MEAN
#include "Windows.h"
#include "avrt.h"
#include "benchmark.h"
#include "dwmapi.h"
#include "resource.h"
#include <timeapi.h>
#include "d3d11.h"
#include <DirectXMath.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "PowrProf.lib")
#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "winmm.lib")

#define ReleaseCOM(x) { if(x) { x->Release(); x = 0; } }

module D3d11App;

ID3D11Device *d3dDev;
ID3D11DeviceContext *d3dContext;
DirectX::XMFLOAT4X4 matrixView;
DirectX::XMFLOAT4X4 matrixProj;
int clientHeight;
int clientWidth;
bool startFullscreen;
bool aspectLock;
double aspectRatio;
HWND hWnd;
c_config *config = NULL;
std::unique_ptr<c_input_handler> g_ih;

LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    static D3d11App *app = 0;
    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCT *cs = (CREATESTRUCT *)lParam;
            app = (D3d11App *)cs->lpCreateParams;
            return 0;
        }
    }

    if (app)
        return app->MsgProc(msg, wParam, lParam);
    else
        return DefWindowProc(hWnd, msg, wParam, lParam);
}

D3d11App *D3d11App::instance = nullptr;

D3d11App::D3d11App(HINSTANCE hInstance)
{
    instance = this;
    fullscreen = FALSE;
    fullscreen_request = -1;
    window_width = 0;
    window_width_pending = false;
    sync_mode = default_sync_mode;
    refresh_multiple = 1;
    frame_rate = 60.0;
    next_frame = 0.0;
    this->hInstance = hInstance;
    hWnd = 0;
    paused = false;
    minimized = false;
    maximized = false;
    resizing = false;
    resized = false;
    startFullscreen = false;

    d3dDev = 0;
    d3dContext = 0;
    swapChain = 0;
    depthStencilBuffer = 0;
    renderTargetView = 0;
    depthStencilView = 0;

    caption = "";
    clearColor = s_color(0.0f, 0.0f, 0.0f, 1.0f);
    clientWidth = 960;
    clientHeight = 600;

    aspectLock = false;
    aspectRatio = 0.0;

    config = NULL;

    power_request = NULL;
}

D3d11App::~D3d11App()
{
    timeEndPeriod(1);
    if (avrt_handle != 0) {
        AvRevertMmThreadCharacteristics(avrt_handle);
    }
    DwmEnableMMCSS(FALSE);

    if (swapChain)
        swapChain->SetFullscreenState(false, NULL);

       //KillTimer(hWnd, 0);
    if (d3dContext)
        d3dContext->ClearState();

    ReleaseCOM(renderTargetView);
    ReleaseCOM(depthStencilView);
    ReleaseCOM(swapChain);
    ReleaseCOM(depthStencilBuffer);
    ReleaseCOM(d3dContext);
    ReleaseCOM(d3dDev);

    if (config)
        delete config;
    if (power_request)
        CloseHandle(power_request);
}

HINSTANCE D3d11App::GetInstance()
{
    return hInstance;
}

HWND D3d11App::GetWnd()
{
    return hWnd;
}

bool D3d11App::is_fullscreen()
{
    if (instance->fullscreen_request != -1)
        return instance->fullscreen_request;
    return instance->fullscreen;
}

void D3d11App::set_fullscreen(bool enable)
{
    instance->fullscreen_request = enable;
}

int D3d11App::get_sync_mode()
{
    return instance->sync_mode;
}

void D3d11App::set_sync_mode(int mode)
{
    instance->sync_mode = mode;
}

bool D3d11App::get_pause_on_lost_focus()
{
    return instance->pause_on_lost_focus;
}

//only changed from a menu, so the window has focus: nothing is paused or ignored that would need undoing
void D3d11App::set_pause_on_lost_focus(bool enable)
{
    instance->pause_on_lost_focus = enable;
}

void D3d11App::set_frame_rate(double rate)
{
    instance->frame_rate = rate > 0.0 ? rate : 60.0;
}

double D3d11App::get_refresh_rate()
{
    DEVMODE mode = {};
    mode.dmSize = sizeof(mode);
    if (!EnumDisplaySettings(NULL, ENUM_CURRENT_SETTINGS, &mode))
        return 0.0;
    return mode.dmDisplayFrequency;
}

//the number of refreshes in one 60Hz frame, so a 120Hz display presents every second refresh.  0 if the
//display isn't ~60Hz or a multiple of it.  Windows reports 59.94Hz as 59.
int D3d11App::get_refresh_multiple()
{
    double rate = get_refresh_rate();
    if (rate <= 0.0)
        return 0;
    int multiple = (int)std::round(rate / 60.0);
    if (multiple < 1 || multiple > 4) //Present syncs to at most 4 refreshes
        return 0;
    double per_frame = rate / multiple;
    if (per_frame < 59.0 || per_frame > 60.5)
        return 0;
    return multiple;
}

const char *D3d11App::get_sync_mode_name(int mode)
{
    return mode == SYNC_TIMER ? "timer" : "vsync";
}

int D3d11App::parse_sync_mode(const std::string &name)
{
    for (int mode = 0; mode < SYNC_COUNT; mode++) {
        if (name == get_sync_mode_name(mode))
            return mode;
    }
    return -1;
}

bool D3d11App::set_window_width(int width)
{
    instance->window_width = get_window_width(width);
    instance->window_width_pending = true;
    return config->set_config_values({{"app.x", std::to_string(width)}});
}

//app.x is the windowed mode client width.  0, or a width too wide for the screen (e.g., one saved on a
//larger monitor), uses a fraction of the screen's work area instead.
int D3d11App::get_window_width(int configured)
{
    RECT work_area;
    SystemParametersInfo(SPI_GETWORKAREA, 0, &work_area, 0);
    int work_width = work_area.right - work_area.left;
    if (configured <= 0 || configured > work_width)
        return (int)(work_width * default_window_scale);
    return configured;
}

bool D3d11App::save_window_width()
{
    return config->set_config_values({{"app.x", std::to_string(window_width)}});
}

//resizes the client area to width, with the height from the aspect ratio
void D3d11App::resize_window(int width)
{
    if (maximized)
        ShowWindow(hWnd, SW_RESTORE);
    int height = (int)(width / aspectRatio);
    SetWindowPos(hWnd, NULL, 0, 0, width + window_adj_x, height + window_adj_y,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void D3d11App::OnPause(bool paused)
{
    for (auto &task : *c_task::task_list) {
        task->on_pause(paused);
    }
}

int D3d11App::Run()
{
    MSG msg = {0};
    double dt = 0.0;
    while (msg.message != WM_QUIT && c_task::task_list->size() > 0) {
        if (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        else {
            //window changes are made between frames (like Alt+Enter) where every task sees the resize.
            //the width only applies to windowed mode, so it waits until fullscreen is left, and it's
            //done before entering fullscreen so that leaving fullscreen restores the new width.
            if (window_width_pending && !fullscreen) {
                resize_window(window_width);
                window_width_pending = false;
            }
            if (fullscreen_request != -1) {
                swapChain->SetFullscreenState(fullscreen_request, NULL);
                fullscreen_request = -1;
            }
            if (!paused) {
                g_ih->poll(dt, ignore_input);
                d3dContext->ClearRenderTargetView(renderTargetView, (float *)&clearColor);
                d3dContext->ClearDepthStencilView(depthStencilView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
                int r = 999;
                int params = 0;
                for (auto i = c_task::task_list->begin(); i != c_task::task_list->end(); /* ++i*/) {
                    auto task = *i;
                    if (resized)
                        task->resize();
                    r = task->update(dt, r, &params);
                    if (task->dead) {
                        delete task;
                        i = c_task::task_list->erase(i);
                    }
                    else
                        ++i;
                }

                std::for_each(c_task::task_list->rbegin(), c_task::task_list->rend(),
                              [](c_task *task) { task->draw(); });

                d3dContext->Flush();

                //on a 120Hz display a 60Hz frame is held for two refreshes, and so on
                swapChain->Present(sync_mode == SYNC_VSYNC ? (refresh_multiple ? refresh_multiple : 1) : 0, 0);
                //d3dContext->OMSetRenderTargets(1, &renderTargetView, depthStencilView);
            }
            else
                Sleep(250);

            //without vsync the timer is the frame clock.  the deadline advances by a fixed step rather
            //than being measured from the end of the last frame, so overshoot doesn't accumulate into a
            //drift; if a stall (or a mode change) leaves it more than a frame behind, it starts again
            //from now instead of racing to catch up
            if (sync_mode == SYNC_TIMER && !benchmark_mode && !timedemo) {
                double frame_ticks = (double)liFreq.QuadPart / frame_rate;
                QueryPerformanceCounter(&liCurrent);
                if (next_frame < (double)liCurrent.QuadPart - frame_ticks)
                    next_frame = (double)liCurrent.QuadPart;
                next_frame += frame_ticks;
                for (;;) {
                    QueryPerformanceCounter(&liCurrent);
                    double remaining = (next_frame - (double)liCurrent.QuadPart) * 1000.0 / liFreq.QuadPart;
                    if (remaining <= 0.0)
                        break;
                    if (remaining > 2.0)
                        Sleep(1);
                    else
                        Sleep(0);
                }
            }

            QueryPerformanceCounter(&liCurrent);

            dt = ((liCurrent.QuadPart - liPrev.QuadPart) * 1000 / (float)liFreq.QuadPart);
            liPrev = liCurrent;
            resized = false;
        }
    }
    for (auto i = c_task::task_list->begin(); i != c_task::task_list->end();) {
        auto task = *i;
        delete task;
        i = c_task::task_list->erase(i);
    }
    delete c_task::task_list;
    return (int)msg.wParam;
}

void D3d11App::Init(char *config_file_name, c_task *init_task, void *params)
{
    int screenWidth = GetSystemMetrics(SM_CXSCREEN);
    int screenHeight = GetSystemMetrics(SM_CYSCREEN);

    config = new c_config();
    config->read_config_file(config_file_name);
    clientWidth = get_window_width(config->get_int("app.x", default_window_width));
    if (clientWidth < 2)
        clientWidth = 2;
    window_width = clientWidth;
    aspectRatio = (double)screenWidth / (double)screenHeight;
    aspectLock = config->get_bool("app.aspect_lock", default_aspect_lock);
    startFullscreen = config->get_bool("app.fullscreen", default_fullscreen);
    refresh_multiple = get_refresh_multiple();
    //an unrecognized mode, or no setting at all, uses the default
    sync_mode = parse_sync_mode(config->get_string("sync_mode", get_sync_mode_name(default_sync_mode)));
    if (sync_mode < 0)
        sync_mode = default_sync_mode;
    if (benchmark_mode || timedemo) {
        //vsync off; the timer is skipped as well, so frames run as fast as they can
        sync_mode = SYNC_TIMER;
    }
    pause_on_lost_focus = config->get_bool("app.pause_on_lost_focus", default_pause_on_lost_focus);
    ignore_input = 0;
    avrt_handle = 0;
    timeBeginPeriod(1);
    //SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    task_index = 0;

    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    avrt_handle = AvSetMmThreadCharacteristics("Pro Audio", &task_index);
    AvSetMmThreadPriority(avrt_handle, AVRT_PRIORITY_CRITICAL);
    clientHeight = (int)(clientWidth / aspectRatio);

    fullscreen = startFullscreen;
    InitWnd();
    if (!InitD3d())
        return;

    if (swapChain) {
        swapChain->SetFullscreenState(fullscreen, NULL);
        DXGI_MODE_DESC mode = {0};
        mode.Width = clientWidth;
        mode.Height = clientHeight;
        swapChain->ResizeTarget(&mode);
    }
    DwmEnableMMCSS(!fullscreen);
    if (fullscreen)
        ShowCursor(FALSE);

       //SetTimer(hWnd, 0, 30000, NULL);

    disable_screensaver();

    c_task::add_task(init_task, params);

    QueryPerformanceFrequency(&liFreq);
    QueryPerformanceCounter(&liPrev);
    QueryPerformanceCounter(&liCurrent);

    PROCESS_POWER_THROTTLING_STATE PowerThrottling;
    RtlZeroMemory(&PowerThrottling, sizeof(PowerThrottling));
    PowerThrottling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;

    PowerThrottling.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    PowerThrottling.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &PowerThrottling, sizeof(PowerThrottling));
}

void D3d11App::disable_screensaver()
{
    REASON_CONTEXT rc = {0};
    rc.Version = POWER_REQUEST_CONTEXT_VERSION;
    rc.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
    rc.Reason.SimpleReasonString = (LPWSTR)L"NoDoz";
    if (power_request = PowerCreateRequest(&rc)) {
        PowerSetRequest(power_request, PowerRequestDisplayRequired);
        PowerSetRequest(power_request, PowerRequestExecutionRequired);
    }
}

void D3d11App::OnResize()
{
    d3dContext->OMSetRenderTargets(0, 0, 0);
    ReleaseCOM(renderTargetView);
    ReleaseCOM(depthStencilView);
    ReleaseCOM(depthStencilBuffer);
    d3dContext->ClearState();
    //the back buffer can't be resized until its views are gone, and released objects are destroyed on a flush
    d3dContext->Flush();
    swapChain->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
    DXGI_MODE_DESC mode = {0};
    mode.Width = clientWidth;
    mode.Height = clientHeight;

    swapChain->ResizeTarget(&mode);

    ID3D11Texture2D *backBuffer;
    swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)(&backBuffer));
    d3dDev->CreateRenderTargetView(backBuffer, 0, &renderTargetView);
    ReleaseCOM(backBuffer);

    
    depthStencilDesc.Width = clientWidth;
    depthStencilDesc.Height = clientHeight;
    depthStencilDesc.MipLevels = 1;
    depthStencilDesc.ArraySize = 1;
    depthStencilDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthStencilDesc.SampleDesc.Count = 1;
    depthStencilDesc.SampleDesc.Quality = 0;
    depthStencilDesc.Usage = D3D11_USAGE_DEFAULT;
    depthStencilDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    depthStencilDesc.CPUAccessFlags = 0;
    depthStencilDesc.MiscFlags = 0;

    d3dDev->CreateTexture2D(&depthStencilDesc, 0, &depthStencilBuffer);
    d3dDev->CreateDepthStencilView(depthStencilBuffer, 0, &depthStencilView);

    d3dContext->OMSetRenderTargets(1, &renderTargetView, depthStencilView);

    D3D11_VIEWPORT vp;
    vp.TopLeftX = 0.0f;
    vp.TopLeftY = 0.0f;
    vp.Width = (float)clientWidth;
    vp.Height = (float)clientHeight;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;

    d3dContext->RSSetViewports(1, &vp);
    //a fullscreen switch can change the display mode
    refresh_multiple = get_refresh_multiple();
    resized = true;
}

void D3d11App::UpdateScene(float dt)
{
}

void D3d11App::DrawScene()
{
}

LRESULT D3d11App::MsgProc(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                if (pause_on_lost_focus) {
                    paused = true;
                    OnPause(paused);
                }
                else {
                    ignore_input = 1;
                }
            }
            else {
                if (pause_on_lost_focus) {
                    paused = false;
                    OnPause(paused);
                }
                else {
                    ignore_input = 0;
                }
            }
            return 0;
        case WM_SIZE:
            clientWidth = LOWORD(lParam);
            clientHeight = HIWORD(lParam);
            if (d3dDev) {
                BOOL fs;
                if (SUCCEEDED(swapChain->GetFullscreenState(&fs, NULL))) {
                    if (fs != fullscreen) {
                        fullscreen = fs;
                        DwmEnableMMCSS(!fullscreen);
                        ShowCursor(!fullscreen);
                    }
                }
                if (wParam == SIZE_MINIMIZED) {
                    if (!paused) {
                        paused = true;
                        OnPause(paused);
                    }
                    minimized = true;
                    maximized = false;
                }
                else if (wParam == SIZE_MAXIMIZED) {
                    if (paused) {
                        paused = false;
                        OnPause(paused);
                    }
                    minimized = false;
                    maximized = true;
                    OnResize();
                }
                else if (wParam == SIZE_RESTORED) {
                    if (minimized) {
                        if (paused) {
                            paused = false;
                            OnPause(paused);
                        }
                        minimized = false;
                        OnResize();
                    }
                    else if (maximized) {
                        if (paused) {
                            paused = false;
                            OnPause(paused);
                        }
                        maximized = false;
                        OnResize();
                    }
                    else if (resizing) {
                    }
                    else {
                        OnResize();
                    }
                }
            }
            return 0;

        case WM_ENTERSIZEMOVE:
            if (!paused) {
                paused = true;
                OnPause(paused);
            }
            resizing = true;
            return 0;

        case WM_EXITSIZEMOVE:
            if (paused) {
                paused = false;
                OnPause(paused);
            }
            resizing = false;
            OnResize();
            //save the width the window was dragged to
            if (!fullscreen && !maximized && clientWidth != window_width) {
                window_width = clientWidth;
                save_window_width();
            }
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        case WM_MENUCHAR:
            return MAKELRESULT(0, MNC_CLOSE);

        case WM_GETMINMAXINFO: {
            ((MINMAXINFO *)lParam)->ptMinTrackSize.x = window_adj_x + 1;
            ((MINMAXINFO *)lParam)->ptMinTrackSize.y = window_adj_y + 1;
        }
            return 0;

        case WM_SIZING:
            if (aspectLock && aspectRatio > 0.0) {

                RECT *r = (RECT *)lParam;
                int w = r->right - r->left - window_adj_x;
                r->bottom = r->top + (int)(w / aspectRatio) + window_adj_y;
            }
            return 0;

        case WM_KEYUP:
            OnKeyUp(wParam);
            return 0;

       //case WM_TIMER:
    //    switch (wParam)
    //    {
    //    case 0:
    //        INPUT input;
    //        input.type = INPUT_KEYBOARD;
    //        input.ki.wVk = 0x88; //Unassigned virtual keycode
    //        input.ki.dwFlags = KEYEVENTF_KEYUP;
    //        SendInput(1, &input, sizeof(INPUT));
    //        return 0;
    //    }
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

void D3d11App::InitWnd()
{
    WNDCLASS wc;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_ICON1));
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszMenuName = 0;
    wc.lpszClassName = "D3d11AppWndClass";

    if (!RegisterClass(&wc)) {
        MessageBox(0, "RegisterClass failed", 0, 0);
        PostQuitMessage(0);
    }

    RECT r = {0, 0, clientWidth, clientHeight};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, false);
    int width = r.right - r.left;
    int height = r.bottom - r.top;
    window_adj_x = width - clientWidth;
    window_adj_y = height - clientHeight;

    hWnd = CreateWindow("D3d11AppWndClass", caption.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, width,
                        height, 0, 0, hInstance, this);

    if (!hWnd) {
        MessageBox(0, "CreateWindow failed", 0, 0);
        PostQuitMessage(0);
    }
    else {
        ShowWindow(hWnd, SW_SHOW);
        UpdateWindow(hWnd);
    }
}

void D3d11App::SetCaption(std::string cap)
{
    SetWindowText(hWnd, cap.c_str());
}

int D3d11App::InitD3d()
{
    HRESULT hr2 = CreateDXGIFactory(__uuidof(IDXGIFactory), (void **)(&pFactory));
    IDXGIAdapter *pAdapter;
    hr2 = pFactory->EnumAdapters(0, &pAdapter);
    IDXGIOutput *pOutput;
    hr2 = pAdapter->EnumOutputs(0, &pOutput);
    UINT num_modes = 0;
    hr2 = pOutput->GetDisplayModeList(DXGI_FORMAT_R8G8B8A8_UNORM, 0, &num_modes, 0);
    //DXGI_MODE_DESC *pDescs = new DXGI_MODE_DESC[num_modes];
    auto pDescs = std::make_unique<DXGI_MODE_DESC[]>(num_modes);
    hr2 = pOutput->GetDisplayModeList(DXGI_FORMAT_R8G8B8A8_UNORM, 0, &num_modes, pDescs.get());

    UINT createDeviceFlags = 0;
    //#if defined(DEBUG) || defined(_DEBUG)
      //    createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
    //#endif
    //the shaders are shader model 4.0, so any GPU that ran the D3D10 version still can
    const D3D_FEATURE_LEVEL feature_levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    //an explicit adapter requires an unknown driver type
    hr2 = D3D11CreateDevice(pAdapter, D3D_DRIVER_TYPE_UNKNOWN, 0, createDeviceFlags, feature_levels,
                            (UINT)std::size(feature_levels), D3D11_SDK_VERSION, &d3dDev, NULL, &d3dContext);
    if (FAILED(hr2)) {
        MessageBox(0, "Unable to create a Direct3D device", "Error", MB_OK);
        exit(1);
    }

    IDXGIDevice1 *pDXGIDevice;
    hr2 = d3dDev->QueryInterface(__uuidof(IDXGIDevice1), (void **)&pDXGIDevice);

    hr2 = pDXGIDevice->SetMaximumFrameLatency(1);

    DXGI_OUTPUT_DESC output_desc;
    pOutput->GetDesc(&output_desc);

    DXGI_MODE_DESC target_mode = {0};
    target_mode.Width = output_desc.DesktopCoordinates.right - output_desc.DesktopCoordinates.left;
    target_mode.Height = output_desc.DesktopCoordinates.bottom - output_desc.DesktopCoordinates.top;
    hr2 = pOutput->FindClosestMatchingMode(&target_mode, &matching_mode, d3dDev);
    if (hr2 == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE) {
        sd.BufferDesc.Width = clientWidth;
        sd.BufferDesc.Height = clientHeight;
        sd.BufferDesc.RefreshRate.Numerator = 60;
        sd.BufferDesc.RefreshRate.Denominator = 1;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        sd.BufferDesc.ScanlineOrdering = DXGI_MODE_SCANLINE_ORDER_UNSPECIFIED;
        sd.BufferDesc.Scaling = DXGI_MODE_SCALING_UNSPECIFIED;
    }
    else {
        sd.BufferDesc = matching_mode;
    }
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    sd.BufferCount = 1;
    sd.OutputWindow = hWnd;
    sd.Windowed = true;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    sd.Flags = 0;

    hr2 = pFactory->CreateSwapChain(d3dDev, &sd, &swapChain);

    OnResize();
    ReleaseCOM(pOutput);
    ReleaseCOM(pAdapter);
    ReleaseCOM(pFactory);

    return 1;
}

void D3d11App::OnKeyUp(WPARAM wParam)
{
}
