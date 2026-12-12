module;
#include "Windows.h"
#include "PowrProf.h"
#include "time.h"
#include <sstream>
#include <xmmintrin.h>
#include <algorithm>
#include <pmmintrin.h>
#include "benchmark.h"
#include <string_view>
#include <ranges>
#include "d3d11.h"
#include <DirectXMath.h>
#include <filesystem>

#define ReleaseCOM(x) { if(x) {x->Release(); x = 0; } }

module nemulator;

import system;
import nemulator.menu;
import nes;
import interpolate;

extern ID3D11Device *d3dDev;
extern ID3D11DeviceContext *d3dContext;
extern DirectX::XMFLOAT4X4 matrixView;
extern DirectX::XMFLOAT4X4 matrixProj;
extern int clientHeight;
extern int clientWidth;
extern bool startFullscreen;
extern bool aspectLock;
extern double aspectRatio;
extern HWND hWnd;
extern std::string app_title;

extern c_config *config;
extern std::unique_ptr<c_input_handler> g_ih;

HANDLE g_start_event;

c_nemulator::c_nemulator()
{
    done_events = NULL;
    selectedPanel = 0;
    inGame = false;
    sound = 0;
    font1 = 0;
    font2 = 0;
    font3 = 0;
    key_font = 0;
    splash_font = 0;
    wall_rows = 0;
    max_fps = 60.0;
    for (int i = 0; i < fps_records; i++)
        fps_history[i] = 0.0;
    fps_index = 0;
    menu = 0;
    paused = false;
    g_start_event = CreateEvent(NULL, TRUE, TRUE, NULL);
    stats = NULL;
    nsf_stats = NULL;
    disk_indicator = NULL;
    audio_info = NULL;
    qam = NULL;
    system_filter = 0;
    title_scroll_game = NULL;
    title_scroll_state = TITLE_SCROLL_WAIT_START;
    title_scroll_timer = 0.0;
    title_scroll_offset = 0.0;
    title_overflow = 0;
    settings_in_game = false;
    sync_mode_at_open = 0;
    pause_on_lost_focus_at_open = false;
    app_paused = false;
    splash_done = 0;
    splash_timer = SPLASH_TIMER_TOTAL_DURATION;
#if defined(DEBUG)
    splash_timer = 1.0f;
#endif
    splash_fade_timer = 1.0;
    splash_stage = 0;
    loaded = 0;
    num_games = 0;
    rom_count = 0;
    preload = false;
    load_thread_handle = 0;
    show_suspend = false;

    master_volume = 1.0f;

    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
}

void c_nemulator::kill_threads()
{
    for (auto &game_thread : game_threads)
    {
        ResumeThread(game_thread->thread_handle);
        game_thread->kill = 1;
        SetEvent(game_thread->start_event);
        WaitForSingleObject(game_thread->thread_handle, INFINITE);
        CloseHandle(game_thread->start_event);
        CloseHandle(game_thread->done_event);
        CloseHandle(game_thread->thread_handle);
    }
    game_threads.clear();
}

c_nemulator::~c_nemulator()
{
    delete font1;
    delete font2;
    delete font3;
    delete key_font;
    delete splash_font;
    kill_threads();
    for (auto &game : gameList)
    {
        delete game;
    }
}

void c_nemulator::LoadFonts()
{
    //sizes are design pixels (see ui::px)
    struct s_fonts {
        c_font **font;
        const char *face;
        double size;
    };

    s_fonts fonts[] = {
        {&font2, ui::text_face, 16.0},
        {&key_font, ui::text_face, 14.0},
    };

    for (auto f : fonts) {
        delete *f.font;
        *f.font = ui::make_font(f.face, f.size);
    }

    //these are sized by the height of their line, as a fraction of the client height.  the title is as
    //tall as it was before the menus were restyled
    delete font1;
    font1 = new c_font((int)(clientHeight * .08), ui::display_face, ui::display_weight);
    delete font3;
    font3 = new c_font((int)(clientHeight * .9), ui::display_face, ui::display_weight);
    delete splash_font;
    splash_font = new c_font((int)(clientHeight * .08), ui::display_face, ui::display_weight);
}

void c_nemulator::init(void *params)
{
    Init();
    init_threads();
}

DWORD WINAPI c_nemulator::game_thread(LPVOID lpParam)
{
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);

    s_game_thread *t = (s_game_thread*)lpParam;
    while(true)
    {
        WaitForSingleObject(t->start_event, INFINITE);
        if (t->kill)
            break;
        for (auto &g : t->game_list)
        {
            if (g->system && g->system->is_loaded())
                g->system->emulate_frame();
        }
        SetEvent(t->done_event);
    }

    return 0;
};

int c_nemulator::init_threads()
{
    SYSTEM_INFO sysinfo;
    GetSystemInfo( &sysinfo );
    DWORD num_procs = sysinfo.dwNumberOfProcessors;
    num_threads = 0;
    for (int i = 0; i < (int)(num_procs * 2) && i < 64; i++)
    {
        //s_game_thread *t = new s_game_thread;
        auto t = std::make_unique<s_game_thread>();
        t->start_event = CreateEvent(NULL, FALSE, FALSE, NULL);
        t->done_event = CreateEvent(NULL, FALSE, FALSE, NULL);
        t->kill = 0;
        t->thread_handle = CreateThread(NULL, 0, c_nemulator::game_thread, t.get(), 0, NULL);
        num_threads++;
        game_threads.push_back(std::move(t));
    }

    return 0;
}
void c_nemulator::Init()
{
    status = new c_status();
    add_task(status, NULL);
    disk_indicator = new c_disk_indicator();
    add_task(disk_indicator, NULL);

    LoadFonts();
    sound = std::make_unique<c_sound>();
    if (!sound->init()) {
        MessageBox(NULL, "Sound initialization failed", "Error", MB_OK);
        exit(1);
    }

    fastscroll = false;
    scroll_fade_timer = 0.0;

    int panel_columns = config->get_int("menu_columns", default_menu_columns);
    if (panel_columns < 3)
        panel_columns = 3;
    int panel_rows = (int)((panel_columns-1) * c_texture_panel::tile_width / ((double)clientWidth/clientHeight) * .82 / c_texture_panel::tile_height); //not sure where .82 comes from...

    wall_rows = panel_rows;
    mainPanel2 = std::make_unique<c_texture_panel>(panel_rows, panel_columns);
    mainPanel2->x = 0.0f;
    mainPanel2->y = 0.0f;
    mainPanel2->z = 0.0f;
    mainPanel2->in_focus = true;
    sharpness = (float)std::clamp(config->get_double("sharpness", default_sharpness), 0.0, 1.0);
    mainPanel2->set_sharpness(sharpness);
    texturePanels[0] = mainPanel2.get();
    mainPanel2->scanlines = config->get_bool("scanlines", default_scanlines);

    //drops down from the top of the menu for jumping to a letter or showing another system
    qam = new c_qam();
    qam->set_valid_chars(mainPanel2->get_valid_chars());
    add_task(qam, NULL);

    QueryPerformanceFrequency(&liFreq);

    //center x, y on panel center
    eye_x = (float)(((panel_columns - 1) * c_texture_panel::tile_width) / 2);
    eye_y = (float)((((panel_rows - 1) * c_texture_panel::tile_height) / 2) * -1.2);  //y is offset -20% to shift panel up on display


    //given a vertical field of view of 45 degrees, and clientWidth/clientHeight aspect ratio,
    //determine the horizontal field of view
    fov_h = (float)(2.0 * atan(((double)clientWidth/clientHeight) * tan( fovy/2.0) ));

    //using the horizontal field of view, determine how far back to place the camera
    eye_z = -(eye_x/tan(fov_h/2));

    mainPanel2->zoomDestX = eye_x;
    mainPanel2->zoomDestY = eye_y;
    mainPanel2->zoomDestZ = (float)(eye_z + (1.0 / tan( fovy/2.0 )));
    DirectX::XMStoreFloat4x4(&matrixView, DirectX::XMMatrixLookAtLH(DirectX::XMVectorSet(eye_x, eye_y, eye_z, 0.0f),
                                                                    DirectX::XMVectorSet(eye_x, eye_y, 0.0f, 0.0f),
                                                                    DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f)));

    menu_delay = config->get_double("menu_delay", default_menu_delay);

    preload = config->get_bool("preload", default_preload);

    show_suspend = config->get_bool("show_suspend", default_show_suspend);

    load_system_settings();

    if (menu_delay < 1.0)
        menu_delay = 1.0;

    configure_input();

    //the mode is honored even when the display doesn't suit it, so say so instead
    if (D3d11App::get_sync_mode() == D3d11App::SYNC_VSYNC && D3d11App::get_refresh_multiple() == 0) {
        char buf[96];
        sprintf_s(buf, sizeof(buf), "Vsync needs a ~60Hz display; this display is %dHz",
                  (int)D3d11App::get_refresh_rate());
        startup_message = buf;
    }

    QueryPerformanceCounter(&liLast);
    OnResize();

}

//the default button assignments, also used to generate nemulator.ini
struct s_button_default
{
    BUTTONS button;
    std::string config_base;
    std::string config_name;
    unsigned int default_key;
    int repeat_mode;
};
static const unsigned int ALIAS = 0x80000000;
// clang-format off
static const s_button_default button_defaults[] =
{
        { BUTTON_1LEFT,         "joy1",     "left",    VK_LEFT,                1 },
        { BUTTON_1RIGHT,        "joy1",     "right",   VK_RIGHT,               1 },
        { BUTTON_1UP,           "joy1",     "up",      VK_UP,                  1 },
        { BUTTON_1DOWN,         "joy1",     "down",    VK_DOWN,                1 },
        { BUTTON_1A,            "joy1",     "a",       88,                     0 },
        //turbo defaults are per system, from its turbo_buttons list
        { BUTTON_1A_TURBO,      "joy1",     "a_turbo", 0,                      0 },
        { BUTTON_1B,            "joy1",     "b",       90,                     0 },
        { BUTTON_1B_TURBO,      "joy1",     "b_turbo", 0,                      0 },
        { BUTTON_1C_TURBO,      "joy1",     "c_turbo", 0,                      0 },
        { BUTTON_1C,            "joy1",     "c",       0x43,                   0 },
        { BUTTON_1SELECT,       "joy1",     "select",  VK_OEM_4,               0 },
        { BUTTON_1START,        "joy1",     "start",   VK_OEM_6,               0 },
        { BUTTON_SMS_PAUSE,     "joy1.sms", "pause",   ALIAS | BUTTON_1START,  0 },

        { BUTTON_2LEFT,         "joy2",     "left",    0,                      1 },
        { BUTTON_2RIGHT,        "joy2",     "right",   0,                      1 },
        { BUTTON_2UP,           "joy2",     "up",      0,                      1 },
        { BUTTON_2DOWN,         "joy2",     "down",    0,                      1 },
        { BUTTON_2A,            "joy2",     "a",       0,                      0 },
        { BUTTON_2A_TURBO,      "joy2",     "a_turbo", 0,                      0 },
        { BUTTON_2B,            "joy2",     "b",       0,                      0 },
        { BUTTON_2B_TURBO,      "joy2",     "b_turbo", 0,                      0 },
        { BUTTON_2C_TURBO,      "joy2",     "c_turbo", 0,                      0 },
        { BUTTON_2SELECT,       "joy2",     "select",  0,                      0 },
        { BUTTON_2START,        "joy2",     "start",   0,                      0 },


        { BUTTON_STATS,          "",        "",        VK_F9,                  0 },
        { BUTTON_MASK_SIDES,     "",        "",        VK_F8,                  0 },
        { BUTTON_SPRITE_LIMIT,   "",        "",        VK_F7,                  0 },
        { BUTTON_AUDIO_INFO,     "",        "",        VK_F4,                  0 },
        { BUTTON_RESET,          "",        "",        VK_F2,                  0 },
        { BUTTON_LEFT_SHIFT,     "",        "",        VK_LSHIFT,              0 },
        { BUTTON_RIGHT_SHIFT,    "",        "",        VK_RSHIFT,              0 },
        { BUTTON_ESCAPE,         "",        "",        VK_ESCAPE,              0 },
        { BUTTON_RETURN,         "",        "",        VK_RETURN,              0 },
        { BUTTON_DEC_SHARPNESS,  "",        "",        0x39,                   1 },
        { BUTTON_INC_SHARPNESS,  "",        "",        0x30,                   1 },

        { BUTTON_SWITCH_DISK,    "",        "",        VK_F5,                  0 },

        { BUTTON_VOLUME_UP,      "",        "",        VK_OEM_PLUS,            1 },
        { BUTTON_VOLUME_DOWN,    "",        "",        VK_OEM_MINUS,           1 },

        { BUTTON_SCANLINES,      "",        "",        VK_F12,                 0 },

        //not configurable so the arrow keys always work in menus
        { BUTTON_MENU_UP,        "",        "",        VK_UP,                  1 },
        { BUTTON_MENU_DOWN,      "",        "",        VK_DOWN,                1 },
        { BUTTON_MENU_LEFT,      "",        "",        VK_LEFT,                1 },
        { BUTTON_MENU_RIGHT,     "",        "",        VK_RIGHT,               1 },
        //joypad only; see update_menu_inputs and update_return_triggers
        { BUTTON_MENU_OK,        "",        "",        0,                      0 },
        { BUTTON_MENU_BACK,      "",        "",        0,                      0 },
        { BUTTON_MENU_QAM,       "",        "",        0,                      0 },
        { BUTTON_HOME_CHORD,     "",        "",        0,                      0 },
};
// clang-format on

void c_nemulator::configure_input()
{
    int num_buttons = sizeof(button_defaults) / sizeof(s_button_default);
    g_ih = std::make_unique<c_input_handler>(BUTTON_COUNT);
    g_ih->set_pair(BUTTON_1LEFT, BUTTON_1RIGHT);
    g_ih->set_pair(BUTTON_1UP, BUTTON_1DOWN);
    g_ih->set_pair(BUTTON_2LEFT, BUTTON_2RIGHT);
    g_ih->set_pair(BUTTON_2UP, BUTTON_2DOWN);
    
    for (int i = 0; i < num_buttons; i++)
    {
        int j = i;
        int default_key = button_defaults[i].default_key;
        int button = button_defaults[i].button;
        std::string key = button_defaults[i].config_base + "." + button_defaults[i].config_name;
        if (default_key & ALIAS)
        {
            default_key &= ALIAS - 1;
            for (int k = 0; k < num_buttons; k++)
            {
                if (button_defaults[k].button == default_key)
                {
                    j = k;
                    default_key = button_defaults[k].default_key;
                    break;
                }
            }
        }

        std::string joy_base = button_defaults[j].config_base + ".joy";
        std::string joy_key = joy_base +  "." + button_defaults[j].config_name;
        int repeat_mode = button_defaults[j].repeat_mode;
        int d = key == "." ? default_key : config->get_int(key, default_key);
        g_ih->set_button_keymap(button, d);
        g_ih->set_repeat_mode(button, repeat_mode);
        g_ih->set_button_joymap(button, g_ih->get_controller_index(config->get_string(joy_base, "none")),
                                config->get_int(joy_key, -1));
        g_ih->set_button_type(button, config->get_int(joy_key + ".type", 0));
    }

    g_ih->set_button_group(BUTTON_UP, {BUTTON_MENU_UP});
    g_ih->set_button_group(BUTTON_DOWN, {BUTTON_MENU_DOWN});
    g_ih->set_button_group(BUTTON_LEFT, {BUTTON_MENU_LEFT});
    g_ih->set_button_group(BUTTON_RIGHT, {BUTTON_MENU_RIGHT});
    g_ih->set_button_group(BUTTON_CANCEL, {BUTTON_MENU_BACK, BUTTON_ESCAPE});
    g_ih->set_button_group(BUTTON_OK, {BUTTON_MENU_OK, BUTTON_RETURN});

    std::map<int, c_input_bindings::s_config_name> config_names;
    for (auto &b : button_defaults)
    {
        if (b.config_base != "")
            config_names[b.button] = {b.config_base, b.config_name};
    }
    input_bindings.init(config_names);
    update_menu_inputs();
}

//on the keyboard, menus use only the arrows, Enter and Esc; a game's keys (e.g., [ and ] for NES
//select and start) do nothing there.  A joypad works in menus through every system's bindings (see
//c_input_bindings::get_menu_inputs), with the running game's meanings first in its menu.  Call
//whenever bindings change or a game starts or ends
void c_nemulator::update_menu_inputs()
{
    std::string running;
    if (inGame) {
        running = ((c_system_container *)texturePanels[selectedPanel]->GetSelected())->get_input_identifier();
    }
    auto inputs = input_bindings.get_menu_inputs(running);
    for (int button : {BUTTON_MENU_UP, BUTTON_MENU_DOWN, BUTTON_MENU_LEFT, BUTTON_MENU_RIGHT, BUTTON_MENU_OK,
                       BUTTON_MENU_BACK, BUTTON_MENU_QAM}) {
        g_ih->set_any_inputs(button, inputs[button]);
    }
}

//how the running game returns to the menu with a joypad (the keyboard always uses Esc): the system's
//chord, or player 1's start+select joypad inputs if it doesn't have one.  It's held for menu_delay if the
//game uses all of its buttons
void c_nemulator::update_return_triggers()
{
    c_system_container *g = (c_system_container *)texturePanels[selectedPanel]->GetSelected();
    auto &identifier = g->get_input_identifier();
    auto chord = input_bindings.get_return_chord(identifier);
    std::vector<c_input_handler::s_binding> chord_inputs = chord ? *chord : input_bindings.get_default_chord(identifier);
    return_chord_hold = std::ranges::all_of(chord_inputs, [&](const c_input_handler::s_binding &input) {
        return input_bindings.uses_input(identifier, input);
    });
    g_ih->set_all_inputs(BUTTON_HOME_CHORD, chord_inputs);
}

//writes a config file with every setting at its default, documenting what each one does.  The rom paths
//and button assignments come from the same tables nemulator itself uses.
bool c_nemulator::write_default_config(const std::string &filename)
{
    auto yes_no = [](bool value) { return value ? "true" : "false"; };
    auto &registry = system_registry::get_registry();
    std::ostringstream f;

    f << ";" << "nemulator configuration\n"
         ";\n"
         ";This file was written with every setting at its default value.  Removing a setting, or this\n"
         ";whole file, restores its default.\n"
         "\n;\n;Paths\n;\n";

    for (auto &si : registry) {
        if (si.is_arcade)
            continue;
        const std::string &extension = si.extension != "" ? si.extension : si.identifier;
        f << "\n;Location of ." << extension << " roms (" << si.name << ")\n"
          << si.identifier << ".rom_path = " << default_rom_path << si.identifier << "\n"
          << ";Location of .ram files.  If unspecified, or the directory doesn't exist, the rom path is used.\n"
          << si.identifier << ".save_path = " << default_rom_path << si.identifier << "\n";
    }

    std::string arcade_sets;
    for (auto &si : registry) {
        if (si.is_arcade)
            arcade_sets += (arcade_sets.empty() ? "" : ", ") + si.identifier;
    }
    f << "\n;Location of arcade roms.  Each set is in its own directory here, named after the set:\n"
         ";" << arcade_sets << "\n"
         ";A set can be kept elsewhere by giving it its own path, e.g., pacman.rom_path\n"
         "arcade.rom_path = " << default_arcade_rom_path << "\n";

    f << "\n;\n;Display\n;\n"
         "\n;x resolution for windowed mode, y resolution is computed from the aspect ratio.  0 (the\n"
         ";default) uses " << (int)(D3d11App::default_window_scale * 100) << "% of the screen width, as does a width too wide for the screen.  Saved\n"
         ";when the window is resized, and reset by settings > display > reset to defaults.\n"
         "app.x = " << D3d11App::default_window_width << "\n"
         "\n;Start in fullscreen mode?  Also changed by settings > display.\n"
         "app.fullscreen = " << yes_no(D3d11App::default_fullscreen) << "\n"
         "\n;Image scaling sharpness, from 0.0 (soft) to 1.0 (sharp).  Also changed by settings > display.\n"
         "sharpness = " << format_sharpness(default_sharpness) << "\n"
         "\n;Enable scanlines.  Also changed by settings > display.\n"
         "scanlines = " << yes_no(default_scanlines) << "\n"
         "\n;Aspect ratio lock, i.e., constrain window dimensions on resize\n"
         "app.aspect_lock = " << yes_no(D3d11App::default_aspect_lock) << "\n"
         "\n;How emulation is paced.  Also changed by settings > general.\n"
         ";  vsync - vsync on, with the audio rate adjusted to match the display.  Needs a ~60Hz display,\n"
         ";          or a multiple of it (120, 180, 240), which is presented every nth refresh.\n"
         ";  timer - vsync off, with frames paced by a timer: 60Hz in the menu, and the running system's\n"
         ";          rate in a game.  A variable refresh rate (g-sync/freesync) display is recommended.\n"
         ";A mode named here is used even if the display doesn't suit it.\n"
         ";\n"
         ";On a display that is not ~60Hz or a multiple of it, no setting avoids artifacts entirely: at\n"
         ";144Hz, for example, a 60Hz frame lasts 2.4 refreshes, so frames are either presented when\n"
         ";ready (tearing, in fullscreen) or held for an uneven number of refreshes (judder).  Setting\n"
         ";the display to 60Hz - or 120Hz, where vsync holds each frame for exactly two refreshes -\n"
         ";avoids this, as does a variable refresh rate display with timer mode.\n"
         "sync_mode = " << D3d11App::get_sync_mode_name(D3d11App::default_sync_mode) << "\n";

    f << "\n;\n;Menu\n;\n"
         "\n;Number of columns in the menu.  The number of rows is computed automatically.  Minimum is 3.\n"
         "menu_columns = " << default_menu_columns << "\n"
         "\n;Preload roms for smoother scrolling when first launched.  May cause long startup delays.\n"
         "preload = " << yes_no(default_preload) << "\n"
         "\n;Pause emulation when the application loses focus.  Otherwise, it keeps running but ignores input.\n"
         ";Also changed by settings > general.\n"
         "app.pause_on_lost_focus = " << yes_no(D3d11App::default_pause_on_lost_focus) << "\n"
         "\n;Show the suspend computer option in the quit menu\n"
         "show_suspend = " << yes_no(default_show_suspend) << "\n"
         "\n;How long, in ms, start+select need to be held to show the menu in a game.  The default keeps\n"
         ";it clear of games that use the combo themselves (e.g., Crystal Mines); 0 shows it immediately.\n"
         "menu_delay = " << default_menu_delay << "\n";

    f << "\n;\n;Systems\n;\n"
         "\n;Limit sprites per line as the hardware does, e.g., to 8 on the NES.  Without the limit, every\n"
         ";sprite is shown, so games that flicker sprites to work around it don't flicker, but sprites a\n"
         ";game hides using the limit are shown as well.  Also changed by settings > system.\n";
    std::vector<std::string> sprite_limit_systems;
    for (auto &si : registry) {
        const std::string &identifier = si.get_input_identifier();
        if (!si.has_sprite_limit || std::ranges::contains(sprite_limit_systems, identifier))
            continue;
        sprite_limit_systems.push_back(identifier);
        f << identifier << ".limit_sprites = " << yes_no(default_limit_sprites) << "\n";
    }

    f << "\n;Show an indicator in the corner of the screen while a disk is being read or written, e.g., by\n"
         ";the Famicom Disk System (nes), whose loads can take several seconds.  Also changed by\n"
         ";settings > system.\n";
    std::vector<std::string> disk_indicator_systems;
    for (auto &si : registry) {
        const std::string &identifier = si.get_input_identifier();
        if (!si.has_disk_indicator || std::ranges::contains(disk_indicator_systems, identifier))
            continue;
        disk_indicator_systems.push_back(identifier);
        f << identifier << ".disk_indicator = " << yes_no(default_disk_indicator) << "\n";
    }

    f << "\n;\n;Input\n;\n"
         "\n;Keyboard assignments, as hex virtual-key codes:\n"
         ";https://learn.microsoft.com/windows/win32/inputdev/virtual-key-codes\n"
         ";Unassigned buttons are commented out.\n";

    std::string previous_base;
    for (auto &b : button_defaults) {
        if (b.config_base == "")
            continue; //not configurable, e.g., the function keys
        if (get_turbo_target(b.button) != BUTTON_COUNT)
            continue; //turbo toggles are per system, and have no default
        unsigned int key = b.default_key;
        if (key & ALIAS) {
            //shares another button's assignment, e.g., sms pause uses start
            for (auto &a : button_defaults) {
                if (a.button == (key & (ALIAS - 1))) {
                    key = a.default_key;
                    break;
                }
            }
        }
        if (b.config_base != previous_base) {
            f << "\n";
            previous_base = b.config_base;
        }
        char value[16];
        sprintf_s(value, sizeof(value), "0x%02X", key);
        f << (key ? "" : ";") << b.config_base << "." << b.config_name << " = " << (key ? value : "0") << "\n";
    }

    f << R"ini(
;Joystick assignments
;
;The controller a player uses, by its ID.  Unassigned by default.  To find a controller's ID, assign one of
;its buttons in settings > input, then look for the .device line that's added at the end of this file.
;
;joy1.joy = 057e-2007-0123456789ab
;
;Each button is then joy1.joy.<button>, with an optional .type:
;
; 0 - Button (default)
;     Value = button number
;
; 1 - Axis
;     Check if YYYY axis is above XXXX threshold (or below XXXX threshold if XXXX is negative).
;
;     Value = 0xXXXXYYYY
;     XXXX = signed threshold %.
;     YYYY = Axis number (0 = X, 1 = Y, 2 = Z)
;
; 2 - POV Hat (D-Pad)
;     POV Hat position is measured in 100ths of degrees.  Up = 0, Right = 9000, etc.
;     Check if POV hat is between YYYY and XXXX position.
;
;     Value = 0xXXXXYYYY
;     XXXX = high position
;     YYYY = low position
;
;Xbox 360 controller (D-Pad)
;
;joy1.joy = 045e-028e
;joy1.joy.left.type = 2
;joy1.joy.left = 0x7B0C57E4
;joy1.joy.right.type = 2
;joy1.joy.right = 0x34BC1194
;joy1.joy.up.type = 2
;joy1.joy.up = 0x11947B0C
;joy1.joy.down.type = 2
;joy1.joy.down = 0x57E434BC
;joy1.joy.a = 0
;joy1.joy.a_turbo = 1
;joy1.joy.b = 2
;joy1.joy.b_turbo = 3
;joy1.joy.select = 6
;joy1.joy.start = 7
;
;Xbox 360 controller (Analog stick)
;
;joy1.joy = 045e-028e
;joy1.joy.left.type = 1
;joy1.joy.left = 0xDF00
;joy1.joy.right.type = 1
;joy1.joy.right = 0x2100
;joy1.joy.up.type = 1
;joy1.joy.up = 0xDF01
;joy1.joy.down.type = 1
;joy1.joy.down = 0x2101
;joy1.joy.a = 0
;joy1.joy.a_turbo = 1
;joy1.joy.b = 2
;joy1.joy.b_turbo = 3
;joy1.joy.select = 6
;joy1.joy.start = 7

;Per-system input configuration
;
;Settings > input (press Esc in the game menu or in a game) saves assignments for each system at the
;end of this file, prefixed with the system: )ini";

    std::vector<std::string> input_systems;
    for (auto &si : registry) {
        const std::string &identifier = si.get_input_identifier();
        if (std::find(input_systems.begin(), input_systems.end(), identifier) == input_systems.end())
            input_systems.push_back(identifier);
    }
    for (size_t i = 0; i < input_systems.size(); i++)
        f << (i ? ", " : "") << input_systems[i];

    f << R"ini(.
;Only assignments that differ from the joy1/joy2 settings above are saved; everything else uses those
;settings, which the menu never changes.  Resetting a system to defaults removes its lines.
;
;nes.joy1.a = 0x4B            keyboard key, 0 = none
;nes.joy1.joy.a.device = 057e-2007-0123456789ab    controller ID, or none
;nes.joy1.joy.a.type = 0      joystick mapping type and value, as described above
;nes.joy1.joy.a = 2
)ini";

    std::ofstream out(filename);
    if (!out.is_open())
        return false;
    out << f.str();
    out.close();
    return !out.fail();
}

void c_nemulator::resize()
{
    OnResize();
}
void c_nemulator::OnResize()
{
    LoadFonts();
    //the title's width depends on the font size, so start its scroll over
    title_scroll_game = NULL;

    float aspect = (float)clientWidth/clientHeight;
    DirectX::XMStoreFloat4x4(&matrixProj, DirectX::XMMatrixPerspectiveFovLH((float)fovy, aspect, 1.0f, 1000.0f));
}

void c_nemulator::RunGames()
{
    if (!inGame)
    {
        if (texturePanels[selectedPanel]->get_num_items() > 0)
        {
            int x = 0;
            for (auto &game_thread : game_threads)
            {
                SetEvent(game_thread->start_event);
            }
            WaitForMultipleObjects((DWORD)game_threads.size(), done_events.get(), TRUE, INFINITE);
        }
    }
    else {
        c_system_container *g = (c_system_container *)texturePanels[selectedPanel]->GetSelected();
        auto ih = (c_input_handler *)g_ih.get();

        auto &button_map = g->get_button_map();
        g->system->set_input(ih->get_console_input(button_map));

        g->system->emulate_frame();
        if (benchmark_mode || timedemo) {
            if (++benchmark_frame_count == benchmark_frames) {
                if (timedemo) {
                    auto end = clock::now();
                    auto elapsed = std::chrono::duration<double, std::milli>(end - start).count();
                    char buf[64];
                    double s = elapsed / 1000.0;
                    double fps = benchmark_frames / s;
                    sprintf(buf, "%i frames in %.2fs, %.2f fps", benchmark_frames, s, fps);
                    MessageBox(NULL, buf, "", MB_OK);
                }
                PostQuitMessage(0);
            }
        }
    }
}

void c_nemulator::handle_button_reset(s_button_handler_params* params)
{
    c_system_container* g = (c_system_container*)texturePanels[selectedPanel]->GetSelected();
    if (g == NULL)
        return;
    if (g->system->is_loaded())
    {
        g->system->reset();
        status->add_message("Reset");
    }
}

void c_nemulator::handle_button_audio_info(s_button_handler_params *params)
{
    if (audio_info)
    {
        audio_info->dead = true;
        audio_info = NULL;
    }
    else
    {
        audio_info = new c_audio_info();
        audio_info->x = eye_x;
        audio_info->y = eye_y;
        audio_info->z = (float)(eye_z + (1.0 / tan(fov_h / 2)));
        add_task(audio_info, NULL);
    }
}

void c_nemulator::handle_button_stats(s_button_handler_params *params)
{
    if (stats)
    {
        stats->dead = true;
        stats = NULL;
    }
    else
    {
        stats = new c_stats();
        add_task(stats, NULL);
    }
}

void c_nemulator::handle_button_mask_sides(s_button_handler_params *params)
{
    c_system_container* g = (c_system_container*)texturePanels[selectedPanel]->GetSelected();
    g->mask_sides = !g->mask_sides;
    if (g->mask_sides) {
        status->add_message("Side mask enabled");
    }
    else {
        status->add_message("Side mask disabled");
    }
}

void c_nemulator::handle_button_sprite_limit(s_button_handler_params *params)
{
    c_system_container* g = (c_system_container*)texturePanels[selectedPanel]->GetSelected();
    if (g->has_sprite_limit() && g->system && g->system->is_loaded())
    {
        c_system *n = g->system.get();
        n->set_sprite_limit(!n->get_sprite_limit());
        if (n->get_sprite_limit())
            status->add_message("Sprites limited");
        else
            status->add_message("Sprites unlimited");
    }
}

void c_nemulator::handle_button_scanlines(s_button_handler_params *params)
{
    auto &t = texturePanels[selectedPanel]->scanlines;
    t = !t;
    status->add_message(std::string("Scanlines ") + (t ? "enabled" : "disabled"));
}

void c_nemulator::adjust_sharpness(float value)
{
    if (value < 0.0f && sharpness <= 0.0f)
        return;
    if (value > 0.0f && sharpness >= 1.0f)
        return;
    set_sharpness(sharpness + value);
    status->add_message("Set sharpness to " + format_sharpness(sharpness));
}

void c_nemulator::set_sharpness(float value)
{
    sharpness = value;
    if (sharpness < 0.0f + .0001f)
        sharpness = 0.0f;
    if (sharpness + .0001f > 1.0f)
        sharpness = 1.0f;
    mainPanel2->set_sharpness(sharpness);
}

std::string c_nemulator::format_sharpness(float value)
{
    char buf[8];
    sprintf_s(buf, sizeof(buf), "%.3f", value);
    return buf;
}

void c_nemulator::set_scanlines(bool enabled)
{
    for (int i = 0; i < num_texture_panels; i++)
        texturePanels[i]->scanlines = enabled;
}

void c_nemulator::adjust_volume(int value)
{
    const int min_volume = 0;
    const int max_volume = 100;
    if (value < 0 && sound->master_volume <= min_volume)
        return;
    if (value > 0 && sound->master_volume >= max_volume)
        return;
    sound->set_volume(sound->master_volume + value);
    char buf[8];
    sprintf_s(buf, sizeof(buf), "%d", sound->master_volume);
    status->add_message("Set volume to " + std::string(buf));
}

void c_nemulator::handle_button_dec_sharpness(s_button_handler_params *params)
{
    adjust_sharpness(-sharpness_step);
}

void c_nemulator::handle_button_inc_sharpness(s_button_handler_params *params)
{
    adjust_sharpness(sharpness_step);
}

void c_nemulator::handle_button_volume_up(s_button_handler_params *params)
{
    adjust_volume(5);
}

void c_nemulator::handle_button_volume_down(s_button_handler_params *params)
{
    adjust_volume(-5);
}


void c_nemulator::handle_button_menu_right(s_button_handler_params *params)
{
    if (params->result & c_input_handler::RESULT_REPEAT_EXTRAFAST && !texturePanels[selectedPanel]->is_last_col())
    {
        texturePanels[selectedPanel]->set_scroll_duration(20.0);
        fastscroll = true;
    }
    else if (params->result & c_input_handler::RESULT_REPEAT_FAST && !texturePanels[selectedPanel]->is_last_col())
    {
        texturePanels[selectedPanel]->set_scroll_duration(50.0);
        fastscroll = true;
    }
    else
        texturePanels[selectedPanel]->set_scroll_duration(180.0);
    texturePanels[selectedPanel]->NextColumn();
}

void c_nemulator::handle_button_menu_left(s_button_handler_params *params)
{
    if (params->result & c_input_handler::RESULT_REPEAT_EXTRAFAST && !texturePanels[selectedPanel]->is_first_col())
    {
        texturePanels[selectedPanel]->set_scroll_duration(20.0);
        fastscroll = true;
    }
    else if (params->result & c_input_handler::RESULT_REPEAT_FAST && !texturePanels[selectedPanel]->is_first_col())
    {
        texturePanels[selectedPanel]->set_scroll_duration(50.0);
        fastscroll = true;
    }
    else
        texturePanels[selectedPanel]->set_scroll_duration(180.0);
    texturePanels[selectedPanel]->PrevColumn();
}

void c_nemulator::handle_button_menu_up(s_button_handler_params *params)
{
    if (texturePanels[selectedPanel]->PrevRow())
    {
        show_qam();
    }
}

void c_nemulator::handle_button_menu_down(s_button_handler_params *params)
{
    if (texturePanels[selectedPanel]->NextRow())
    {
        int c = texturePanels[selectedPanel]->GetSelectedColumn();
        selectedPanel++;
        texturePanels[selectedPanel]->move_to_column(c);
    }
}

void c_nemulator::handle_button_menu_cancel(s_button_handler_params *params)
{
    show_quit_menu();
}

void c_nemulator::show_quit_menu(int selected)
{
    c_menu::s_menu_items mi;

    const char* m[] = { "Exit nemulator", "Settings", "Suspend computer" };
    mi.num_items = show_suspend ? 3 : 2;
    mi.items = (char**)m;
    mi.selected = selected;
    add_task(new c_menu(), (void*)&mi);
    menu = MENU_QUIT;
}

void c_nemulator::show_settings_menu(int selected)
{
    c_menu::s_menu_items mi;
    const char* m[] = { "General", "Input", "Display", "System" };
    mi.num_items = 4;
    mi.items = (char**)m;
    mi.selected = selected;
    mi.title = "Settings";
    add_task(new c_menu(), (void*)&mi);
    menu = MENU_SETTINGS;
}

void c_nemulator::show_display_menu()
{
    display_settings_at_open = {sharpness, mainPanel2->scanlines, D3d11App::is_fullscreen()};

    c_options_menu::s_params p = {
        .title = "Display",
        .items = {
            {
                .label = "Sharpness",
                .get_value = [this]() { return format_sharpness(sharpness); },
                .change = [this](int direction) { set_sharpness(sharpness + direction * sharpness_step); },
                .repeat = true,
                .get_fraction = [this]() { return (double)sharpness; },
            },
            {
                .label = "Scanlines",
                .get_value = [this]() { return std::string(mainPanel2->scanlines ? "On" : "Off"); },
                .change = [this](int) { set_scanlines(!mainPanel2->scanlines); },
            },
            {
                .label = "Display mode",
                .get_value = []() { return std::string(D3d11App::is_fullscreen() ? "Fullscreen" : "Windowed"); },
                .change = [](int) { D3d11App::set_fullscreen(!D3d11App::is_fullscreen()); },
            },
            {
                .label = "Reset to defaults",
                .change =
                    [this](int) {
                        set_sharpness(default_sharpness);
                        set_scanlines(default_scanlines);
                        D3d11App::set_fullscreen(D3d11App::default_fullscreen);
                        if (!D3d11App::set_window_width(D3d11App::default_window_width))
                            status->add_message("Unable to save window width to nemulator.ini");
                    },
                .confirm_label = "Press again to reset to defaults",
            },
        },
        .parent = "Settings",
    };
    add_task(new c_options_menu(), &p);
    menu = MENU_DISPLAY;
}

//writes the settings changed in the display menu to nemulator.ini, in place
void c_nemulator::save_display_settings()
{
    auto &opened = display_settings_at_open;
    std::vector<std::pair<std::string, std::string>> values;
    //compare as saved, so stepping away and back to the same value doesn't count as a change
    if (format_sharpness(sharpness) != format_sharpness(opened.sharpness))
        values.push_back({"sharpness", format_sharpness(sharpness)});
    if (mainPanel2->scanlines != opened.scanlines)
        values.push_back({"scanlines", mainPanel2->scanlines ? "true" : "false"});
    bool fullscreen = D3d11App::is_fullscreen();
    if (fullscreen != opened.fullscreen)
        values.push_back({"app.fullscreen", fullscreen ? "true" : "false"});

    if (!values.empty() && !config->set_config_values(values))
        status->add_message("Unable to save display settings to nemulator.ini");
}

void c_nemulator::show_general_menu()
{
    sync_mode_at_open = D3d11App::get_sync_mode();
    pause_on_lost_focus_at_open = D3d11App::get_pause_on_lost_focus();

    c_options_menu::s_params p = {
        .title = "General",
        .items = {
            {
                .label = "Sync mode",
                .get_value = []() { return std::string(D3d11App::get_sync_mode() == D3d11App::SYNC_TIMER ? "Timer" : "Vsync"); },
                .change =
                    [](int direction) {
                        //enter moves forward, the same as right
                        if (direction == 0)
                            direction = 1;
                        int mode = (D3d11App::get_sync_mode() + direction + D3d11App::SYNC_COUNT) %
                                   D3d11App::SYNC_COUNT;
                        D3d11App::set_sync_mode(mode);
                    },
            },
            {
                .label = "Pause in background",
                .get_value = []() { return std::string(D3d11App::get_pause_on_lost_focus() ? "On" : "Off"); },
                .change = [](int) { D3d11App::set_pause_on_lost_focus(!D3d11App::get_pause_on_lost_focus()); },
            },
            {
                .label = "Reset to defaults",
                .change =
                    [](int) {
                        D3d11App::set_sync_mode(D3d11App::default_sync_mode);
                        D3d11App::set_pause_on_lost_focus(D3d11App::default_pause_on_lost_focus);
                    },
                .confirm_label = "Press again to reset to defaults",
            },
        },
        //either mode can be chosen; the one that doesn't suit the display says so
        .get_note = []() -> std::string {
            if (D3d11App::get_sync_mode() == D3d11App::SYNC_TIMER)
                return "A variable refresh rate (G-Sync/FreeSync) display is recommended";
            if (D3d11App::get_refresh_multiple() == 0) {
                char buf[96];
                sprintf_s(buf, sizeof(buf), "Vsync needs a ~60Hz display; this display is %dHz",
                          (int)D3d11App::get_refresh_rate());
                return buf;
            }
            return "";
        },
        .parent = "Settings",
    };
    add_task(new c_options_menu(), &p);
    menu = MENU_GENERAL;
}

//writes the sync mode to nemulator.ini, in place
void c_nemulator::save_general_settings()
{
    std::vector<std::pair<std::string, std::string>> values;
    int mode = D3d11App::get_sync_mode();
    if (mode != sync_mode_at_open)
        values.push_back({"sync_mode", D3d11App::get_sync_mode_name(mode)});
    bool pause = D3d11App::get_pause_on_lost_focus();
    if (pause != pause_on_lost_focus_at_open)
        values.push_back({"app.pause_on_lost_focus", pause ? "true" : "false"});

    if (!values.empty() && !config->set_config_values(values))
        status->add_message("Unable to save general settings to nemulator.ini");
}

void c_nemulator::load_system_settings()
{
    system_settings.clear();
    for (auto &si : system_registry::get_registry()) {
        if (!si.has_sprite_limit && !si.has_disk_indicator)
            continue;
        const std::string &identifier = si.get_input_identifier();
        auto s = std::ranges::find(system_settings, identifier, &s_system_settings::identifier);
        if (s == system_settings.end()) {
            s_system_settings settings = {
                .identifier = identifier,
                .name = si.input_info.name.empty() ? si.name : si.input_info.name,
            };
            s = system_settings.insert(system_settings.end(), settings);
        }
        if (si.has_sprite_limit) {
            s->has_sprite_limit = true;
            s->limit_sprites = config->get_bool(identifier + ".limit_sprites", default_limit_sprites);
        }
        if (si.has_disk_indicator) {
            s->has_disk_indicator = true;
            s->disk_indicator = config->get_bool(identifier + ".disk_indicator", default_disk_indicator);
        }
    }
    std::ranges::sort(system_settings, {}, &s_system_settings::name);
}

void c_nemulator::show_system_menu(int selected)
{
    std::vector<const char *> m;
    for (auto &s : system_settings)
        m.push_back(s.name.c_str());
    c_menu::s_menu_items mi;
    mi.num_items = (int)m.size();
    mi.items = (char **)m.data();
    mi.selected = selected;
    mi.title = "System";
    mi.parent = "Settings";
    add_task(new c_menu(), (void *)&mi);
    menu = MENU_SYSTEM;
}

void c_nemulator::show_system_options_menu()
{
    auto &settings = system_settings[system_settings_index];
    system_settings_at_open = settings;

    c_options_menu::s_params p = {
        .title = settings.name,
        .parent = "System",
    };
    if (settings.has_sprite_limit)
    {
        p.items.push_back({
            .label = "Sprite limit",
            .get_value = [&settings]() { return std::string(settings.limit_sprites ? "On" : "Off"); },
            .change =
                [this, &settings](int) {
                    settings.limit_sprites = !settings.limit_sprites;
                    apply_system_settings(settings);
                },
        });
    }
    if (settings.has_disk_indicator)
    {
        //read each frame while a game runs, so there's nothing to apply
        p.items.push_back({
            .label = "Disk indicator",
            .get_value = [&settings]() { return std::string(settings.disk_indicator ? "On" : "Off"); },
            .change = [&settings](int) { settings.disk_indicator = !settings.disk_indicator; },
        });
    }
    p.items.push_back({
        .label = "Reset to defaults",
        .change =
            [this, &settings](int) {
                settings.limit_sprites = default_limit_sprites;
                settings.disk_indicator = default_disk_indicator;
                apply_system_settings(settings);
            },
        .confirm_label = "Press again to reset to defaults",
    });
    add_task(new c_options_menu(), &p);
    menu = MENU_SYSTEM_OPTIONS;
}

//writes the settings changed in a system's options menu to nemulator.ini, in place
void c_nemulator::save_system_settings()
{
    auto &settings = system_settings[system_settings_index];
    auto &opened = system_settings_at_open;
    std::vector<std::pair<std::string, std::string>> values;
    if (settings.limit_sprites != opened.limit_sprites)
        values.push_back({settings.identifier + ".limit_sprites", settings.limit_sprites ? "true" : "false"});
    if (settings.disk_indicator != opened.disk_indicator)
        values.push_back({settings.identifier + ".disk_indicator", settings.disk_indicator ? "true" : "false"});

    if (!values.empty() && !config->set_config_values(values))
        status->add_message("Unable to save " + settings.name + " settings to nemulator.ini");
}

void c_nemulator::apply_system_settings(const s_system_settings &settings)
{
    //games are still being added until loading is done; they pick up the settings as they're added
    if (!loaded)
        return;
    for (auto g : gameList)
    {
        if (g->get_input_identifier() != settings.identifier)
            continue;
        if (g->has_sprite_limit())
        {
            g->limit_sprites = settings.limit_sprites;
            if (g->system && g->system->is_loaded())
                g->system->set_sprite_limit(settings.limit_sprites);
        }
    }
}

void c_nemulator::handle_button_menu_ok(s_button_handler_params *params)
{
    start_game();
}

void c_nemulator::handle_button_show_qam(s_button_handler_params *params)
{
    show_qam();
}

void c_nemulator::handle_button_turbo(s_button_handler_params* params)
{
    uint32_t button = get_turbo_target(params->button);
    if (button == BUTTON_COUNT)
        return;
    //name the button the way the running system labels it
    c_system_container *g = (c_system_container *)texturePanels[selectedPanel]->GetSelected();
    std::string button_name = "button";
    for (auto &b : g->get_button_map()) {
        if (b.button == button && b.name) {
            button_name = b.name;
            break;
        }
    }
    do_turbo_press(button, button_name);
}

void c_nemulator::handle_button_leave_game(s_button_handler_params* params)
{
    for (int button : {BUTTON_MENU_OK, BUTTON_MENU_BACK, BUTTON_MENU_QAM, BUTTON_HOME_CHORD}) {
        g_ih->ack_button(button);
    }
    show_ingame_menu();
    paused = true;
}

void c_nemulator::show_ingame_menu(int selected_action)
{
    c_system_container *g = (c_system_container *)texturePanels[selectedPanel]->GetSelected();

    ingame_menu_actions = {INGAME_RESUME, INGAME_RESET, INGAME_SETTINGS, INGAME_RETURN_TO_MENU};
    if (g->get_system_name() == "Nintendo FDS")
        ingame_menu_actions.insert(ingame_menu_actions.begin() + 1, INGAME_SWITCH_DISK);

    //indexed by INGAME_ACTION
    static const char *labels[] = {"Resume", "Switch disk", "Reset", "Settings", "Return to menu"};
    std::vector<const char *> items;
    for (int action : ingame_menu_actions)
        items.push_back(labels[action]);

    c_menu::s_menu_items mi;
    mi.num_items = (int)items.size();
    mi.items = (char **)items.data();
    auto selected = std::find(ingame_menu_actions.begin(), ingame_menu_actions.end(), selected_action);
    mi.selected = (int)(selected - ingame_menu_actions.begin());
    add_task(new c_menu(), &mi);
    menu = MENU_INGAME;
}

void c_nemulator::handle_button_switch_disk(s_button_handler_params *params)
{
    c_system_container *g = (c_system_container *)texturePanels[selectedPanel]->GetSelected();
    if (g->get_system_name() == "Nintendo FDS") {
        nes::c_nes *n = ((nes::c_nes *)g->system.get());
        int side = n->switch_disk();
        //the disk indicator shows the side being put in, so the message is only needed without it
        if (side >= 0 && !disk_indicator_enabled(g)) {
            auto activity = n->get_disk_activity();
            if (activity.disks > 1)
                status->add_message("Switch to disk " + std::to_string(activity.disk + 1) + " side " +
                                    (activity.side ? 'B' : 'A'));
            else
                status->add_message(std::string("Switch to side ") + (activity.side ? 'B' : 'A'));
        }
    }
}

bool c_nemulator::disk_indicator_enabled(c_system_container *g)
{
    if (!g->has_disk_indicator())
        return false;
    auto settings = std::ranges::find(system_settings, g->get_input_identifier(), &s_system_settings::identifier);
    return settings != system_settings.end() && settings->disk_indicator;
}

const c_nemulator::s_button_handler c_nemulator::button_handlers[] =
{
    { SCOPE::GAMES_LOADED, {BUTTON_RESET}, true, RESULT_DOWN, &c_nemulator::handle_button_reset },
    { SCOPE::GAMES_LOADED, {BUTTON_AUDIO_INFO}, true, RESULT_DOWN, &c_nemulator::handle_button_audio_info },
    { SCOPE::GAMES_LOADED, {BUTTON_STATS}, true, RESULT_DOWN, &c_nemulator::handle_button_stats },
    { SCOPE::GAMES_LOADED, {BUTTON_MASK_SIDES}, true, RESULT_DOWN ,&c_nemulator::handle_button_mask_sides },
    { SCOPE::GAMES_LOADED, {BUTTON_SPRITE_LIMIT}, true, RESULT_DOWN, &c_nemulator::handle_button_sprite_limit },
    { SCOPE::GAMES_LOADED, {BUTTON_DEC_SHARPNESS}, true, RESULT_DOWN_OR_REPEAT, &c_nemulator::handle_button_dec_sharpness },
    { SCOPE::GAMES_LOADED, {BUTTON_INC_SHARPNESS}, true, RESULT_DOWN_OR_REPEAT, &c_nemulator::handle_button_inc_sharpness },
    { SCOPE::GAMES_LOADED, {BUTTON_VOLUME_UP}, true, RESULT_DOWN_OR_REPEAT, &c_nemulator::handle_button_volume_up },
    { SCOPE::GAMES_LOADED, {BUTTON_VOLUME_DOWN}, true, RESULT_DOWN_OR_REPEAT, &c_nemulator::handle_button_volume_down },
    { SCOPE::GAMES_LOADED, {BUTTON_SCANLINES}, true, RESULT_DOWN, &c_nemulator::handle_button_scanlines },
    { SCOPE::IN_MENU, {BUTTON_RIGHT}, false, RESULT_DOWN_OR_REPEAT, &c_nemulator::handle_button_menu_right },
    { SCOPE::IN_MENU, {BUTTON_LEFT}, false, RESULT_DOWN_OR_REPEAT, &c_nemulator::handle_button_menu_left },
    { SCOPE::IN_MENU, {BUTTON_UP}, false, RESULT_DOWN_OR_REPEAT, &c_nemulator::handle_button_menu_up },
    { SCOPE::IN_MENU, {BUTTON_DOWN}, false, RESULT_DOWN_OR_REPEAT, &c_nemulator::handle_button_menu_down },
    { SCOPE::IN_MENU | SCOPE::NO_GAMES_LOADED, {BUTTON_CANCEL}, false, RESULT_DOWN_OR_REPEAT, &c_nemulator::handle_button_menu_cancel },
    { SCOPE::IN_MENU, {BUTTON_OK}, true, RESULT_DOWN_OR_REPEAT, &c_nemulator::handle_button_menu_ok },
    { SCOPE::IN_MENU, {BUTTON_MENU_QAM}, true, RESULT_DOWN, &c_nemulator::handle_button_show_qam },
    { SCOPE::IN_GAME, {BUTTON_1A_TURBO, BUTTON_1B_TURBO, BUTTON_1C_TURBO, BUTTON_2A_TURBO, BUTTON_2B_TURBO, BUTTON_2C_TURBO}, false, RESULT_DOWN, &c_nemulator::handle_button_turbo },
    //Esc is the keyboard's only way back; a joypad uses the system's chord (update_return_triggers)
    { SCOPE::IN_GAME, {BUTTON_ESCAPE}, false, RESULT_DOWN, &c_nemulator::handle_button_leave_game },
    { SCOPE::IN_GAME, {BUTTON_SWITCH_DISK}, true, RESULT_DOWN, &c_nemulator::handle_button_switch_disk },
};


void c_nemulator::ProcessInput(double dt)
{
    int current_scope = 0;
    if (gameList.size() == 0) {
        current_scope |= SCOPE::NO_GAMES_LOADED;
    }
    else {
        current_scope |= SCOPE::GAMES_LOADED;
        if (inGame)
            current_scope |= SCOPE::IN_GAME;
        else
            current_scope |= SCOPE::IN_MENU;
    }

    //if in menu and fastscrolling, and we've released left/right or reached the ends,
    //disable fastscrolling and fade the postition letter.
    if (current_scope | IN_MENU) {
        if (fastscroll)
        {
            if ((!g_ih->get_result(BUTTON_RIGHT)
                && !g_ih->get_result(BUTTON_LEFT))
                || texturePanels[selectedPanel]->is_first_col()
                || texturePanels[selectedPanel]->is_last_col())
            {
                fastscroll = false;
                scroll_fade_timer = 333.0;
            }
        }
    }

    //this is a lambda so we can 'break' from nested for loops by using return
    auto check_handlers = [&]() [[msvc::forceinline]] {
        for (auto &bh : button_handlers) {
            if (current_scope & bh.scope) {
                for (auto button : bh.button_list) {
                    if (int result = g_ih->get_result(button, bh.ack) & bh.mask) {
                        s_button_handler_params p = { button, result };
                        (this->*bh.func)(&p);
                        return;
                    }
                }
            }
        }
    };

    check_handlers();

    //check the chord that returns to the menu after the handlers.  If Esc is pressed at the same time,
    //handle_button_leave_game() will have already been called and ack'd these buttons,
    //so there is no chance of that function running twice in the same frame.
    if (inGame) {
        auto held = [&](int button) {
            return (g_ih->get_result(button) & (c_input_handler::RESULT_DOWN | c_input_handler::RESULT_DEPRESSED)) &&
                   g_ih->get_hold_time(button) >= menu_delay;
        };
        bool chord = return_chord_hold ? held(BUTTON_HOME_CHORD)
                                       : (g_ih->get_result(BUTTON_HOME_CHORD) & c_input_handler::RESULT_DOWN) != 0;
        if (chord) {
            handle_button_leave_game(NULL); //params not used
        }
    }
}

void c_nemulator::show_qam()
{
    qam->set_char(texturePanels[selectedPanel]->GetSelected()->get_description().c_str()[0]);
    qam->set_systems(system_filters, system_filter);

    qam->activate();
    menu = MENUS::MENU_QAM;
}

//unloads the games in the menu, then rebuilds it with only the games from the chosen system
void c_nemulator::set_system_filter(int filter)
{
    system_filter = filter;
    mainPanel2->clear();
    add_games_to_panel();
    qam->set_systems(system_filters, system_filter);
}

void c_nemulator::add_games_to_panel()
{
    for (auto &game : gameList)
    {
        if (system_filter == 0 || game->get_system_name() == system_filters[system_filter])
            mainPanel2->AddItem(game);
    }
}

void c_nemulator::do_turbo_press(int button, std::string button_name)
{
    if (g_ih->get_result(BUTTON_LEFT_SHIFT) & c_input_handler::RESULT_DEPRESSED)
    {
        g_ih->set_turbo_rate(button, g_ih->get_turbo_rate(button) + 2);
    }
    else if (g_ih->get_result(BUTTON_RIGHT_SHIFT) & c_input_handler::RESULT_DEPRESSED)
    {
        g_ih->set_turbo_rate(button, g_ih->get_turbo_rate(button) - 2);
    }
    else
    {
        int turbo_state = g_ih->get_turbo_state(button);
        g_ih->set_turbo_state(button, !turbo_state);
        status->add_message(button_name + " turbo " + (turbo_state ? "disabled" : "enabled"));
        return;
    }
    char message[64];
    sprintf_s(message, "%s turbo rate: %.1f/s", button_name.c_str(),
        60.0/g_ih->get_turbo_rate(button));
    status->add_message(message);
}

void c_nemulator::leave_game()
{
    c_system *n = ((c_system_container *)texturePanels[selectedPanel]->GetSelected())->system.get();
    n->disable_mixer();
    inGame = false;
    for (int i = 0; i < num_texture_panels; i++)
        texturePanels[i]->Zoom();
    for (auto &game_thread : game_threads)
    {
        ResumeThread(game_thread->thread_handle);
    }
    c_system_container* g = (c_system_container*)texturePanels[selectedPanel]->GetSelected();
    input_bindings.restore(g->get_input_identifier());
    update_menu_inputs();
    D3d11App::set_frame_rate(60.0); //the menu runs at 60Hz
    if (g->is_nes)
    {
        nes::c_nes *n = (nes::c_nes *)g->system.get();
        if (n->get_mapper_number() == 258) { //NFS
            nsf_stats->dead = true;
            nsf_stats = NULL;
        }
    }
    SetWindowText(hWnd, app_title.c_str());
}

void c_nemulator::start_game()
{
    //todo: come back and fix has played logic
    c_system_container *g = (c_system_container*)texturePanels[selectedPanel]->GetSelected();
    c_system *n = g->system.get();
    if (n && n->is_loaded())
    {
        input_bindings.apply(g->get_input_identifier());
        sound->set_num_channels(g->get_num_sound_channels());
        D3d11App::set_frame_rate(g->get_frame_rate());
        inGame = true;
        update_menu_inputs();
        update_return_triggers();
        update_audio_stream();
        n->enable_mixer();
        for (int i = 0; i < num_texture_panels; i++)
            texturePanels[i]->Zoom();
        for (auto &game_thread : game_threads)
        {
            SuspendThread(game_thread->thread_handle);
        }

        if (g->is_nes)
        {
            nes::c_nes *n = (nes::c_nes *)g->system.get();
            if (n->get_mapper_number() == 258) { //NFS
                nsf_stats = new c_nsf_stats();
                nsf_stats->x = eye_x;
                nsf_stats->y = eye_y;
                nsf_stats->z = (float)(eye_z + (1.0 / tan(fov_h / 2)));
                add_task(nsf_stats, g->system.get());
            }
        }
        
        std::string title = g->title;
        std::string system = g->get_system_name();

        SetWindowText(
            hWnd,
            (app_title + " - " + title + " (" + system + ")").c_str());
    }
}

int c_nemulator::update(double dt, int child_result, void *params)
{
    if (menu)
    {
        switch(menu)
        {
        case MENU_QAM:
            if (child_result == c_task::TASK_RESULT_RETURN)
            {
                if (qam->system_chosen())
                {
                    if (qam->get_system() != system_filter)
                        set_system_filter(qam->get_system());
                }
                else
                    texturePanels[selectedPanel]->move_to_char(*(char*)params);
                menu = 0;
            }
            else if (child_result == c_task::TASK_RESULT_CANCEL)
            {
                menu = 0;
            }
            break;
        case MENU_QUIT:
            if (child_result == c_task::TASK_RESULT_RETURN)
            {
                switch (*(int*)params)
                {
                case 0: //quit
                    dead = true;
                    if (status)
                        status->dead = true;
                    if (disk_indicator)
                        disk_indicator->dead = true;
                    if (stats)
                        stats->dead = true;
                    if (nsf_stats)
                        nsf_stats->dead = true;
                    if (audio_info)
                        audio_info->dead = true;
                    if (qam)
                        qam->dead = true;
                    return 0;
                case 1: //settings
                    settings_in_game = false;
                    show_settings_menu();
                    break;
                case 2: //suspend
                    SetSuspendState(FALSE, TRUE, FALSE);
                    break;
                }
                if (menu == MENU_QUIT)
                    menu = 0;
            }
            else if (child_result == c_task::TASK_RESULT_CANCEL)
            {
                menu = 0;
            }
            break;
        case MENU_SETTINGS:
            if (child_result == c_task::TASK_RESULT_RETURN)
            {
                switch (*(int*)params)
                {
                case 0: //general
                    show_general_menu();
                    break;
                case 1: //input
                    add_task(new c_input_config(), &input_bindings);
                    menu = MENU_INPUT_CONFIG;
                    break;
                case 2: //display
                    show_display_menu();
                    break;
                case 3: //system
                    show_system_menu();
                    break;
                }
            }
            else if (child_result == c_task::TASK_RESULT_CANCEL)
            {
                //back to the menu settings was opened from
                if (settings_in_game)
                    show_ingame_menu(INGAME_SETTINGS);
                else
                    show_quit_menu(1); //settings
            }
            break;
        case MENU_INPUT_CONFIG:
            //joypad assignments work in the menu as soon as they're made
            if (input_bindings.take_changed())
                update_menu_inputs();
            if (child_result == c_task::TASK_RESULT_CANCEL)
            {
                if (settings_in_game)
                {
                    //pick up any changes to the current game's buttons
                    c_system_container *g = (c_system_container *)texturePanels[selectedPanel]->GetSelected();
                    input_bindings.apply(g->get_input_identifier());
                    update_return_triggers();
                }
                //back to the settings menu
                show_settings_menu(1); //input
            }
            break;
        case MENU_DISPLAY:
            if (child_result == c_task::TASK_RESULT_CANCEL)
            {
                save_display_settings();
                //back to the settings menu
                show_settings_menu(2); //display
            }
            break;
        case MENU_GENERAL:
            if (child_result == c_task::TASK_RESULT_CANCEL)
            {
                save_general_settings();
                show_settings_menu(0); //general
            }
            break;
        case MENU_SYSTEM:
            if (child_result == c_task::TASK_RESULT_RETURN)
            {
                system_settings_index = *(int *)params;
                show_system_options_menu();
            }
            else if (child_result == c_task::TASK_RESULT_CANCEL)
            {
                show_settings_menu(3); //system
            }
            break;
        case MENU_SYSTEM_OPTIONS:
            if (child_result == c_task::TASK_RESULT_CANCEL)
            {
                save_system_settings();
                show_system_menu(system_settings_index);
            }
            break;
        case MENU_SELECT:
            if (child_result == c_task::TASK_RESULT_RETURN)
            {
                switch (*(int*)params)
                {
                case 0: //play
                    start_game();
                    menu = 0;
                    break;
                case 1: //quit
                    dead = true;
                    return 0;
                case 2: // return to menu
                    break;
                }
                menu = 0;
            } 
            else if (child_result == c_task::TASK_RESULT_CANCEL)
            {
                menu = 0;
            }
            break;
        case MENU_INGAME:
            if (child_result == c_task::TASK_RESULT_RETURN)
            {
                int action = ingame_menu_actions[*(int*)params];
                if (action == INGAME_SETTINGS)
                {
                    //the game stays paused while in settings
                    settings_in_game = true;
                    show_settings_menu();
                    break;
                }
                switch (action)
                {
                case INGAME_RESUME:
                    break;
                case INGAME_RESET:
                    {
                    c_system *n = ((c_system_container *)texturePanels[selectedPanel]->GetSelected())->system.get();
                        n->reset();
                        status->add_message("Reset");
                    }
                    break;
                case INGAME_RETURN_TO_MENU:
                    leave_game();
                    break;
                case INGAME_SWITCH_DISK:
                    handle_button_switch_disk(nullptr);
                    break;
                }
                paused = false;
                menu = 0;
            }
            else if (child_result == c_task::TASK_RESULT_CANCEL)
            {
                paused = false;
                menu = 0;
            }
            break;
        }
    }

    if (splash_done) ProcessInput(dt);
    UpdateScene(dt);
    return 0;
}

void c_nemulator::UpdateScene(double dt)
{
    if (!splash_done)
    {
        switch (splash_stage)
        {
        case 0: //show title
            splash_stage++;
            break;
        case 1: //load games
            if (preload)
                load_thread_handle = CreateThread(NULL, 0, c_nemulator::load_thread, this, 0, NULL);
            else
                LoadGames();
            splash_stage++;
            break;
        case 2:
            splash_timer -= dt;
            if (splash_timer < SPLASH_TIMER_FADE_DURATION)
                splash_timer = SPLASH_TIMER_FADE_DURATION;
            if (loaded)
            {
                if (preload)
                {
                    CloseHandle(load_thread_handle);
                    load_thread_handle = 0;
                }
                if (splash_timer < SPLASH_TIMER_FADE_DURATION)
                    splash_timer = SPLASH_TIMER_FADE_DURATION;
                splash_stage++;
                if (benchmark_mode || timedemo || disable_splash) {
                    splash_done = 1;
                    if (gameList.size() > 0 && (benchmark_mode || timedemo)) {
                        start = clock::now();
                        start_game();
                    }
                }
            }
            break;
        case 3: //fade out
            splash_timer -= dt;
            if (splash_timer <= 0.0)
                splash_done = 1;
            break;
        default:
            break;
        }

        return;
    }

    if (!startup_message.empty()) {
        status->add_message(startup_message);
        startup_message.clear();
    }

    update_audio_stream();

    static double elapsed = 0.0f;
    static int s = 0;

    bool changed = false;
    for (int i = 0; i < num_texture_panels; i++)
    {
        if (texturePanels[i]->Changed())
        {
            changed = true;
            break;
        }
    }

    if (changed)
    {
        GetEvents();
    }
    if (scroll_fade_timer > 0.0)
    {
        scroll_fade_timer -= dt;
        if (scroll_fade_timer < 0.0)
            scroll_fade_timer = 0.0;
    }
    if (!paused)
    {
        if (inGame)
        {
            c_system_container *sc = (c_system_container *)texturePanels[selectedPanel]->GetSelected();
            c_system *system = sc->system.get();

            const float *buf;

            int num_samples = system->get_sound_buf(&buf);
            
            if (!benchmark_mode && !timedemo && !paused) {
                sound->copy(buf, num_samples, sc->get_volume());
                s = sound->sync();
            }
            //the rate is adjusted in both modes; it's what absorbs drift between whatever is pacing
            //frames and the audio device
            system->set_audio_freq(sound->get_requested_freq());
        }
        RunGames();

    }

    for (int i = 0; i < num_texture_panels; i++)
        texturePanels[i]->Update(dt);

    //the disk indicator follows the running game's disk, but isn't shown over the in-game menu
    bool show_disk_indicator = false;
    c_system::s_disk_activity disk_activity;
    if (inGame && !paused)
    {
        c_system_container *g = (c_system_container *)texturePanels[selectedPanel]->GetSelected();
        if (disk_indicator_enabled(g) && g->system && g->system->is_loaded())
        {
            show_disk_indicator = true;
            disk_activity = g->system->get_disk_activity();
        }
    }
    disk_indicator->report(dt, show_disk_indicator, disk_activity);

    update_title_scroll(dt);

    //the quick access menu marks the selected game's letter.  while it's closed, a tab at the top of the menu
    //shows it's there, and which system is being shown
    {
        auto panel = texturePanels[selectedPanel];
        bool has_games = panel->get_num_items() > 0;
        if (has_games)
            qam->set_current_char(panel->GetSelected()->get_description().c_str()[0]);
        bool show_tab = has_games && !inGame && (menu == 0 || menu == MENU_QAM) &&
                        (panel->state == c_texture_panel::STATE_MENU || panel->state == c_texture_panel::STATE_SCROLLING);
        std::string label = system_filter < (int)system_filters.size() ? ui::short_system_name(system_filters[system_filter]) : "";
        qam->set_tab(show_tab, label);
    }

    static int framesDrawn = 0;
    framesDrawn++;

    elapsed += dt;

    if (audio_info != NULL && elapsed >= 10.0)
    {
        if (inGame)
            audio_info->report((int)sound->get_freq(), s, 0, (int)sound->max_freq, (int)sound->min_freq);
    }

    if (elapsed >= 250.0)
    {
        double fps = framesDrawn / (elapsed / 1000.0);
        if (benchmark_mode || timedemo) {
            fps_history[fps_index++ % fps_records] = fps;
            max_fps = 60.0;
            for (int i = 0; i < fps_records; i++)
                if (fps_history[i] > 60.0 && fps_history[i] > max_fps)
                    max_fps = fps_history[i];
            char x[64];
            sprintf(x, "%.2f [%.2f] %.2f", fps, max_fps, 1.0 / fps * 1000.0);
            SetWindowText(hWnd, x);
        }

        if (stats)
        {
            stats->clear();
            c_system_container* game = (c_system_container*)texturePanels[selectedPanel]->GetSelected();
            c_system *system = game->system.get();
            stats->report_stat("fps", fps);
            stats->report_stat("freq", sound->get_freq());
            stats->report_stat("audio position", s);
            stats->report_stat("audio bytes buffered", sound->get_buffered_length());
            stats->report_stat("audio buffer length (ms)", (double)sound->get_buffered_length() / (48000.0 * 2 * 2) * 1000.0);
            stats->report_stat("audio outstanding (ms)", sound->get_outstanding_frames() / 48.0);
            stats->report_stat("audio resets", sound->resets);
            stats->report_stat("audio buffer wait count", (int)sound->buffer_wait_count);
            stats->report_stat("audio.slope", sound->slope);
            stats->report_stat("audio_frequency", sound->audio_frequency);
            stats->report_stat("audio_position", sound->audio_position);
            stats->report_stat("audio_position_diff", sound->audio_position_diff);
            stats->report_stat("audio state", sound->state);
            stats->report_stat("audio.clips", sound->clips);
            stats->report_stat("audio.dBFS_avg", sound->average_db);
            stats->report_stat("audio.dBFS_peak", sound->peak_db);
            stats->report_stat("audio.sample_max", sound->sample_peak);
            std::ostringstream s;
            s << std::hex << std::uppercase << system->get_crc();
            stats->report_stat("CRC", s.str());
            if (game->has_sprite_limit())
                stats->report_stat("sprite limit", system->get_sprite_limit() ? "limited" : "unlimited");

            if (game->is_nes)
            {
                nes::c_nes *n = (nes::c_nes *)system;
                stats->report_stat("mapper #", n->get_mapper_number());
                stats->report_stat("mapper name", n->get_mapper_name());
                switch (n->get_mirroring_mode())
                {
                case 0:
                    stats->report_stat("mirroring", "horizontal");
                    break;
                case 1:
                    stats->report_stat("mirroring", "vertical");
                    break;
                case 2:
                case 3:
                    stats->report_stat("mirroring", "one screen");
                    break;
                case 4:
                    stats->report_stat("mirroring", "four screen");
                    break;
                default:
                    break;
                }
            }
        }
        if (nsf_stats) { //NSF
            c_system_container* game = (c_system_container*)texturePanels[selectedPanel]->GetSelected();
            nes::c_nes *n = (nes::c_nes *)game->system.get();
            nsf_stats->report_stat("Song #", n->read_byte(0x54F7) + 1);
        }
        framesDrawn = 0;
        elapsed = 0.0;
    }
}

void c_nemulator::DrawText(c_font *font, float x, float y, std::string text, s_color color)
{
    RECT r = {(LONG)(clientWidth * x), (LONG)(clientHeight * y), 0, 0};
    ID3D11DepthStencilState *state;
    int oldref;
    d3dContext->OMGetDepthStencilState(&state, (UINT *)&oldref);
    font->draw(text.c_str(), r, 0, color);
    d3dContext->OMSetDepthStencilState(state, oldref);
}

//where the bottom row of games ends on the screen
int c_nemulator::get_wall_bottom()
{
    float bottom = (float)(-(wall_rows - 1) * c_texture_panel::tile_height - 1.0);
    DirectX::XMVECTOR projected = DirectX::XMVector3Project(
        DirectX::XMVectorSet(eye_x, bottom, 0.0f, 1.0f), 0.0f, 0.0f, (float)clientWidth, (float)clientHeight, 0.0f,
        1.0f, DirectX::XMLoadFloat4x4(&matrixProj), DirectX::XMLoadFloat4x4(&matrixView), DirectX::XMMatrixIdentity());
    return std::clamp((int)DirectX::XMVectorGetY(projected), 0, clientHeight);
}

void c_nemulator::update_title_scroll(double dt)
{
    if (inGame || texturePanels[selectedPanel]->get_num_items() == 0)
    {
        //start over when the title is shown again
        title_scroll_game = NULL;
        return;
    }

    c_system_container *g = (c_system_container *)texturePanels[selectedPanel]->GetSelected();
    if (g != title_scroll_game)
    {
        title_scroll_game = g;
        title_scroll_state = TITLE_SCROLL_WAIT_START;
        title_scroll_timer = 0.0;
        title_scroll_offset = 0.0;
        int title_width = font1->measure(g->title.c_str());
        int available_width = (int)(clientWidth * (1.0 - title_margin * 2));
        title_overflow = title_width > available_width ? title_width - available_width : 0;
    }
    if (title_overflow == 0)
        return;

    double scroll_duration = title_overflow / (clientWidth * title_scroll_speed) * 1000.0;
    if (scroll_duration < title_scroll_min_duration)
        scroll_duration = title_scroll_min_duration;

    title_scroll_timer += dt;
    switch (title_scroll_state)
    {
    case TITLE_SCROLL_WAIT_START:
    case TITLE_SCROLL_WAIT_END:
        if (title_scroll_timer >= title_scroll_delay)
        {
            title_scroll_state = title_scroll_state == TITLE_SCROLL_WAIT_START ? TITLE_SCROLL_LEFT : TITLE_SCROLL_RIGHT;
            title_scroll_timer = 0.0;
        }
        break;
    case TITLE_SCROLL_LEFT:
    case TITLE_SCROLL_RIGHT:
        {
            double mu = title_scroll_timer / scroll_duration;
            double from = title_scroll_state == TITLE_SCROLL_LEFT ? 0.0 : title_overflow;
            title_scroll_offset = interpolate::interpolate_cosine(from, title_overflow - from, mu);
            if (mu >= 1.0)
            {
                title_scroll_state = title_scroll_state == TITLE_SCROLL_LEFT ? TITLE_SCROLL_WAIT_END : TITLE_SCROLL_WAIT_START;
                title_scroll_timer = 0.0;
            }
        }
        break;
    }
}

void c_nemulator::draw()
{
    DrawScene();
}

void c_nemulator::DrawScene()
{
    if (!splash_done)
    {
        double alpha = 1.0f;
        if (splash_timer <= 1000.0)
        {
            alpha = (splash_timer / 1000.0) * 1.0;
        }
        RECT r = {0, 0, clientWidth, (long)(clientHeight*.8)};
        ID3D11DepthStencilState *state;
        int oldref;
        d3dContext->OMGetDepthStencilState(&state, (UINT *)&oldref);
        splash_font->draw("nemulator", r, DT_CENTER | DT_VCENTER, s_color(1.0f, 1.0f, 1.0f, (float)alpha));
        if (!loaded && preload && rom_count)
        {
            RECT r2 = {0, 0, clientWidth, (long)(clientHeight * 1.95)};
            char buf[256];
            sprintf_s(buf, 256, "Loading: %d%%", (int)((double)num_games / rom_count * 100.0));
            font2->draw(buf, r2, DT_CENTER | DT_VCENTER, s_color(.46f, .46f, .46f, 1.0));
        }
        d3dContext->OMSetDepthStencilState(state, oldref);
        return;
    }

    if (texturePanels[selectedPanel]->get_num_items() > 0)
    {
        c_system_container *g = (c_system_container*)texturePanels[selectedPanel]->GetSelected();
        for (int i = 0; i < num_texture_panels; i++)
            texturePanels[i]->Draw();

        //the title stays behind an open menu, but the key hints don't, since the keys do something else there
        if (texturePanels[selectedPanel]->state == c_texture_panel::STATE_MENU || texturePanels[selectedPanel]->state == c_texture_panel::STATE_SCROLLING)
        {
            const ui::s_palette &p = ui::palette();
            int wall_bottom = get_wall_bottom();
            int title_height = font1->get_line_height();
            int line_height = font2->get_line_height();
            //centered by what shows: the title's line starts with room for accents above the capitals
            int title_leading = font1->get_internal_leading();
            int footer_top =
                wall_bottom + (clientHeight - wall_bottom - (title_height - title_leading) - line_height) / 2 - title_leading;
            DrawText(font1, (float)(title_margin - title_scroll_offset / clientWidth), (float)footer_top / clientHeight,
                     g->title, p.text);

            ID3D11DepthStencilState *depth_state;
            UINT oldref;
            d3dContext->OMGetDepthStencilState(&depth_state, &oldref);
            int left = (int)(clientWidth * title_margin);
            int right = clientWidth - left;
            int line_center = footer_top + title_height + line_height / 2;
            RECT r = {left, line_center - line_height / 2, right, line_center - line_height / 2 + line_height};
            font2->draw(g->get_system_name().c_str(), r, DT_LEFT | DT_SINGLELINE, p.text_muted);
            if (!menu)
            {
                static const std::vector<ui::s_hint> hints = {{"Enter", "Play"}, {"Esc", "Menu"}};
                int hints_width = ui::measure_hints(key_font, font2, hints);
                ui::draw_hints(key_font, font2, hints, right - hints_width, line_center);
            }
            d3dContext->OMSetDepthStencilState(depth_state, oldref);
            ReleaseCOM(depth_state);
        }

        if (!inGame && !menu && (fastscroll || scroll_fade_timer > 0.0))
        {
            char s[2];
            sprintf_s(s, "%c", toupper(g->title[0]));
            RECT r = { 0, 0, clientWidth, (long)(clientHeight*.8) };
            ID3D11DepthStencilState *state;
            int oldref;
            d3dContext->OMGetDepthStencilState(&state, (UINT *)&oldref);
            font3->draw(s, r, DT_CENTER | DT_VCENTER, s_color(1.0f, 1.0f, 1.0f, .8f));
            d3dContext->OMSetDepthStencilState(state, oldref);
        }

        if (inGame && g->is_nes && g->system->get_crc() == 0x0B0E128F)
        {
            char time[6];
            int nwc_time = 0;
            sprintf_s(time, "%2d:%.2d", nwc_time / 60, nwc_time % 60);
            RECT r = { (LONG)(clientWidth * .02), 0, clientWidth, (LONG)(clientHeight*1.95) };
            ID3D11DepthStencilState *state;
            int oldref;
            d3dContext->OMGetDepthStencilState(&state, (UINT *)&oldref);
            font2->draw(time, r, DT_VCENTER, s_color(1.0f, 1.0f, 1.0f, 1.0f));
            d3dContext->OMSetDepthStencilState(state, oldref);
        }
    }
    else if (!menu)
    {
        DrawText(font1, .05f, .5f, "No roms found\nCheck paths in nemulator.ini\nDefault NES path: c:\\roms\\nes\nDefault SMS path: c:\\roms\\sms", s_color(1.0f, 1.0f, 1.0f, 1.0f));
    }
}
void c_nemulator::on_pause(bool paused)
{
    OnPause(paused);
}
void c_nemulator::OnPause(bool paused)
{
    //the frame loop stops entirely while the application is paused, so the stream is started and
    //stopped here rather than waiting for the next update
    app_paused = paused;
    update_audio_stream();
}

//vsync or the timer paces the menu, so the stream is only needed while a game is actually running
void c_nemulator::update_audio_stream()
{
    bool want_playing = !app_paused && !benchmark_mode && !timedemo && inGame && !paused;
    if (want_playing && !sound->is_playing())
        sound->play();
    else if (!want_playing && sound->is_playing())
        sound->stop();
}

void c_nemulator::GetEvents()
{
    if (done_events)
    {
        done_events.reset();
    }

    std::list<c_texture_panel_item*> panelItems;
    for (int i = 0; i < num_texture_panels; i++)
        texturePanels[i]->GetActive(&panelItems);
    panelItems.sort();
    panelItems.unique();

    if (panelItems.size() > 0)
    {
        done_events = std::make_unique<HANDLE[]>(game_threads.size());
        int x = 0;
        int y = 0;
        for (auto &game_thread : game_threads)
        {
            game_thread->game_list.clear();
            done_events[y++] = game_thread->done_event;
        }

        y = 0;
        for (auto &i : panelItems)
        {
            game_threads[y % game_threads.size()]->game_list.push_back((c_system_container*)i);
            y++;
        }
    }
}

DWORD WINAPI c_nemulator::load_thread(LPVOID param)
{
    c_nemulator *n = (c_nemulator *)param;
    n->LoadGames();
    return 0;
}

void c_nemulator::LoadGames()
{
    std::string arcade_path = config->get_string("arcade.rom_path", default_arcade_rom_path);
    struct s_loadinfo
    {
        std::string rom_path_key;
        std::string save_path_key;
        std::string rom_path_default;
        c_system::s_system_info &system_info;
        
        std::string rom_path;
        std::string save_path;
        std::vector<std::string> file_list;
    };
    std::vector<s_loadinfo> loadinfo;
 
    for (auto &si : system_registry::get_registry()) {
        loadinfo.push_back({
            .rom_path_key = si.identifier + ".rom_path",
            .save_path_key = si.identifier + ".save_path",
            .rom_path_default = si.is_arcade ? arcade_path + "\\" + si.identifier : default_rom_path + si.identifier,
            .system_info = si,
        });
    }

    bool global_mask_sides = config->get_bool("mask_sides", false);

    for (auto &li : loadinfo)
    {
        std::string &extension = li.system_info.extension != "" ? li.system_info.extension : li.system_info.identifier;
        li.rom_path = config->get_string(li.rom_path_key, li.rom_path_default);
        li.save_path = config->get_string(li.save_path_key, li.rom_path_default);
        if (!std::filesystem::exists(li.save_path))
            li.save_path = li.rom_path;

        if (li.system_info.is_arcade) {
            if (std::filesystem::exists(li.rom_path)) {
                rom_count++;
                li.file_list.push_back(li.rom_path + ".dir");
            }
        }
        else {
            std::error_code ec;
            for (auto const &dir_entry : std::filesystem::directory_iterator(li.rom_path, ec)) {
                if (dir_entry.is_regular_file() && dir_entry.path().extension() == "." + extension) {
                    rom_count++;
                    li.file_list.push_back(dir_entry.path().filename().string());
                }
            }
        }
    }
    const int buf_size = 1024 * 64;
    auto buf = std::make_unique_for_overwrite<char[]>(buf_size);
    for (auto &li : loadinfo)
    {
        for (auto &fn : li.file_list)
        {
            num_games++;
            std::string filename = li.rom_path + "\\" + fn;

            if (preload)
            {
                std::ifstream file;
                file.open(filename, std::ios_base::in | std::ios_base::binary);
                if (file.is_open())
                {
                    while (file.read(buf.get(), buf_size));
                    file.close();
                }
            }
            c_system_container *g = new c_system_container(li.system_info, li.rom_path, fn, li.save_path);
            if (li.system_info.name == "Nintendo NES" ||
                li.system_info.name == "Nintendo FDS") {
                g->is_nes = true;
            }
            if (g->has_sprite_limit())
            {
                auto s = std::ranges::find(system_settings, g->get_input_identifier(), &s_system_settings::identifier);
                if (s != system_settings.end())
                    g->limit_sprites = s->limit_sprites;
            }

            if (li.system_info.title != "") {
                //strcpy(g->title, li.system_info.title.c_str());
                g->title = li.system_info.title;
                g->set_description(g->title);
            }
            else {
                g->set_description(fn);
            }
            gameList.push_back(g);
        }
    }

    std::sort(gameList.begin(), gameList.end(), [](const c_system_container* a, const c_system_container* b) {
        std::string a_title = a->title;
        std::string b_title = b->title;
        auto fn = [](char c) { return (char)toupper(c); };
        std::transform(a_title.begin(), a_title.end(), a_title.begin(), fn);
        std::transform(b_title.begin(), b_title.end(), b_title.begin(), fn);
        return a_title < b_title;
    });

    system_filters = {"All"};
    for (auto &game : gameList)
    {
        if (std::find(system_filters.begin(), system_filters.end(), game->get_system_name()) == system_filters.end())
            system_filters.push_back(game->get_system_name());
    }
    //by the names the tabs show, which leave out the maker
    std::sort(system_filters.begin() + 1, system_filters.end(), [](const std::string &a, const std::string &b) {
        return ui::short_system_name(a) < ui::short_system_name(b);
    });

    add_games_to_panel();
    loaded = 1;
}

