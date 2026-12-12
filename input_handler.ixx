module;
#pragma once
#include "windows.h"

export module input_handler;
import nemulator.std;

import nemulator.buttons;
import controllers;

export class c_input_handler
{
public:
    c_input_handler(int buttons);
    virtual ~c_input_handler();
    void poll(double dt, int ignore_input);
    void ack();
    int get_result(int button, bool ack = false);
    double get_hold_time(int button);
    void set_repeat_mode(int button, int mode);
    void set_button_keymap(int button, int key);
    void set_button_joymap(int button, int joy, int joy_button);
    void ack_button(int button);
    void set_button_type(int button, int type);
    void set_button_group(int group, std::vector<int> buttons);
    uint32_t get_console_input(const std::vector<s_button_map> &button_map);
    
    //do something better here
    void enable_extrafast() { extrafast_enabled = 1; }
    void disable_extrafast() { extrafast_enabled = 0; }

    void set_turbo_state(int button, int turbo_enabled);
    int get_turbo_state(int button);
    void set_turbo_rate(int button, int rate);
    int get_turbo_rate(int button);
    enum results
    {
        RESULT_NONE = 0,
        RESULT_DEPRESSED = 1,
        RESULT_UP = 2,
        RESULT_DOWN = 4,
        RESULT_REPEAT = 8,
        RESULT_REPEAT_SLOW = 16,
        RESULT_REPEAT_FAST = 32,
        RESULT_REPEAT_EXTRAFAST = 64
    };
    
    enum type
    {
        TYPE_BUTTON,
        TYPE_AXIS,
        TYPE_POV
    };

    enum axis
    {
        AXIS_X,
        AXIS_Y,
        AXIS_Z
    };

    //keyboard and joystick assignment for a button
    struct s_binding
    {
        int key = 0;        //virtual key code, 0 = none
        int joy = -1;       //controller index (see c_controllers), -1 = none
        int joy_type = TYPE_BUTTON;
        int joy_value = 0;  //button number, axis, or pov range, depending on joy_type
        bool operator==(const s_binding &) const = default;
    };
    s_binding get_binding(int button);
    void set_binding(int button, const s_binding &binding);
    //joypad inputs (from bindings; keys are ignored) a button also responds to: any one of them presses it
    void set_any_inputs(int button, const std::vector<s_binding> &inputs);
    //joypad inputs that press a button only while they're all held, e.g., start+select.  Empty for none
    void set_all_inputs(int button, const std::vector<s_binding> &inputs);
    //whether a binding's joypad input (or key, if it has no joypad input) is active
    bool is_active(const s_binding &input);

    //returns a binding for every key and joystick input that is currently active
    std::vector<s_binding> get_active_inputs();
    //converts controller IDs, which are what's saved, to and from the indexes used in bindings
    int get_controller_index(const std::string &id) { return controllers.get_index(id); }
    const std::string &get_controller_id(int joy) { return controllers.get_id(joy); }
    const std::string &get_controller_name(int joy) { return controllers.get_name(joy); }
    bool is_controller_connected(int joy) { return controllers.is_connected(joy); }
    void set_pair(int button1, int button2)
    {
        pairs.push_back({button1, button2});
    }

  protected:
    bool ackd;
    int num_buttons;
    struct s_state
    {
        int type;
        int state_cur;      //button depressed?
        int state_prev;     //previously depressed?
        int state_result;   //result of poll
        int repeat_count;   //number of slow repeats
        int repeat_enable;  //repeating enabled?
        int depressed_count; //number of samples that the key has been depressed;
        int button_key;     //virtual key code assigned to button
        double hold_time;   //how long has the button been depressed?
        double repeat_time; //next repeat event
        int joy;
        int joy_button;
        int ack;
        int turbo_enabled;
        int turbo_rate;
        int pair_mask;
        std::vector<s_binding> any_inputs;
        std::vector<s_binding> all_inputs;
    };

    struct s_pair
    {
        int button1;
        int button2;
        int prev = 0;
        int mask = 2;
    };
    std::vector<s_pair> pairs;
    std::unique_ptr<s_state[]> state;

    int get_key_state(int key);
    int get_joy_state(int joy, int joy_button);
    int get_joy_pov(int joy, int low, int high);
    int get_joy_axis(int joy, int axis);

    double repeat_start;
    double repeat_rate_slow;
    double repeat_rate_fast;
    double repeat_rate_extrafast;

    c_controllers controllers;
    int repeat_mask;
    int extrafast_enabled;
    int input_ignored;

    std::map<int, std::vector<int>> groups;
};