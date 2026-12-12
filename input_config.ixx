module;
#include "d3d11.h"

export module nemulator:input_config;
import nemulator.std;

import task;
import font;
import vec;
import input_handler;
import nemulator.buttons;
import nemulator.menu;
import ui;

//Button assignments for each system, saved to nemulator.ini.  Buttons without an assignment for a
//system use the defaults from nemulator.ini, which are never modified.
export class c_input_bindings
{
  public:
    using s_binding = c_input_handler::s_binding;
    //nemulator.ini key components for a button, e.g., joy1 and a for joy1.a
    struct s_config_name
    {
        std::string base;
        std::string name;
    };
    //snapshot the defaults and load each system's assignments; call after the defaults have been
    //loaded from nemulator.ini
    void init(const std::map<int, s_config_name> &config_names);
    s_binding get(const std::string &identifier, int button);
    //set and reset save the system's assignments to nemulator.ini, returning false if that fails
    bool set(const std::string &identifier, int button, const s_binding &binding);
    bool reset(const std::string &identifier);
    //whether any assignment has changed since the last call
    bool take_changed() { return std::exchange(changed, false); }
    //assign a system's buttons when entering a game
    void apply(const std::string &identifier);
    //return a system's buttons to the defaults when leaving a game
    void restore(const std::string &identifier);

    //joypad inputs for menus, keyed by BUTTON_MENU_UP/DOWN/LEFT/RIGHT/OK/BACK/QAM, from every system's
    //bindings: directions are directions, the B slots (the left button on each system's pad) go back,
    //A, C and start confirm, and select opens the quick access menu.  An input that means different
    //things in different systems is left out, unless the running system (in a game's menu) binds it,
    //in which case that system's meaning is used.
    std::map<int, std::vector<s_binding>> get_menu_inputs(const std::string &running = "");
    //whether any of a system's buttons, on either player, is bound to this joypad input
    bool uses_input(const std::string &identifier, const s_binding &input);
    static bool same_joy_input(const s_binding &a, const s_binding &b)
    {
        return a.joy == b.joy && a.joy_type == b.joy_type && a.joy_value == b.joy_value;
    }

    //a system's joypad chord to return to the menu in a game.  Unset means the default; an empty chord
    //means none.  On the keyboard, Esc always returns
    std::optional<std::vector<s_binding>> get_return_chord(const std::string &identifier);
    bool set_return_chord(const std::string &identifier, const std::vector<s_binding> &chord);
    //player 1's start and select joypad inputs, if the system has both and both are on a joypad
    std::vector<s_binding> get_default_chord(const std::string &identifier);

  private:
    std::string get_chord_key(const std::string &identifier);
    void load_chord(const std::string &identifier);
    std::map<std::string, std::vector<s_binding>> return_chords;
    struct s_config_keys
    {
        std::string key;
        std::string device;
        std::string type;
        std::string joy;
    };
    s_config_keys get_config_keys(const std::string &identifier, int button);
    void load(const std::string &identifier, int button);
    bool save(const std::string &identifier);
    bool changed = false;

    std::map<int, s_config_name> config_names;
    std::vector<s_binding> defaults;
    //buttons that can be assigned for each system
    std::map<std::string, std::vector<int>> system_buttons;
    std::map<std::string, std::map<int, s_binding>> system_bindings;
};

export class c_input_config : public c_task
{
  public:
    void init(void *params);
    int update(double dt, int child_result, void *params);
    void draw();
    void resize();

  private:
    using s_binding = c_input_handler::s_binding;
    enum STATE
    {
        STATE_SYSTEMS, //choosing a system
        STATE_BUTTONS, //choosing a button
        STATE_LISTEN,  //waiting for a key or joypad input to assign
        STATE_LISTEN_CHORD, //recording joypad inputs held together, to return to the menu
        STATE_RELEASE  //waiting for the input that ended listening to be released
    };
    enum COLUMN
    {
        COLUMN_KEYBOARD,
        COLUMN_JOYPAD
    };
    struct s_button_row
    {
        int button;
        std::string label;
    };
    struct s_system
    {
        std::string label;
        std::string identifier;
        int is_arcade;
        std::string start_label; //player 1's start and select, if the system has them
        std::string select_label;
        std::vector<s_button_row> buttons;
    };

    void listen(double dt);
    void listen_chord(double dt);
    std::string get_chord_name(const s_system &system, const std::vector<s_binding> &inputs);
    std::string get_chord_text(const s_system &system);
    //whether the chord has to be held for a moment, because the game uses all of its buttons
    bool is_chord_held(const s_system &system);
    void draw_systems();
    void draw_buttons();
    static void move_selection(int &selected, int count, int delta, int result);
    static void update_scroll(int &scroll, int selected);
    static int get_display_order(int button);
    static std::string get_key_name(int key);
    //the input alone, e.g., Button 3; draw_buttons shows which controller it's on
    static std::string get_joy_name(const s_binding &binding);

    static constexpr double LISTEN_TIMEOUT = 5000.0;
    static constexpr size_t MAX_CHORD = 4;
    static constexpr int VISIBLE_ROWS = 9;
    //design pixels (see ui::px).  rows are shorter than other menus' so nine fit with the column headings
    static constexpr double ROW_HEIGHT = 42.0;
    static constexpr double SYSTEMS_WIDTH = 600.0;
    static constexpr double BUTTONS_WIDTH = 760.0;
    static constexpr double HEADINGS_HEIGHT = 24.0; //Keyboard and Joypad, above the buttons
    static constexpr double CELL_PADDING = 8.0; //the selected cell's highlight, inside its column
    static constexpr double CELL_HEIGHT = 30.0;
    static constexpr double ICON_GAP = 7.0; //between a chord and its stopwatch
    //where the columns start, as fractions of the panel's text width
    static constexpr double KEYBOARD_LEFT = .44;
    static constexpr double JOYPAD_LEFT = .72;

    c_input_bindings *bindings = nullptr;
    std::vector<s_system> systems;
    int state = STATE_SYSTEMS;
    int column = COLUMN_KEYBOARD;
    int selected_system = 0;
    //the reset row follows the buttons, so selected_button == buttons.size() selects it
    int selected_button = 0;
    int system_scroll = 0;
    int button_scroll = 0;
    bool confirm_reset = false;
    bool save_failed = false;
    double listen_timer = 0.0;
    std::vector<s_binding> held_inputs;
    std::vector<s_binding> chord; //while recording one
    s_binding release_input;
    c_menu_panel panel;
};
