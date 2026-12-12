module;
#include "windows.h"

module input_handler;

c_input_handler::c_input_handler(int buttons)
{
    num_buttons = buttons;
    state = std::make_unique<s_state[]>(num_buttons);
    s_state *s = state.get();
    for (int i = 0; i < num_buttons; i++)
    {
        s->type = 0;
        s->state_cur = 0;
        s->state_prev = 0;
        s->repeat_count = 0;
        s->state_result = 0;
        s->repeat_enable = 0;
        s->button_key = 0;
        s->hold_time = 0.0;
        s->repeat_time = repeat_start;
        s->joy = -1;
        s->joy_button = 0;
        s->ack = 0;
        s->depressed_count = 0;
        s->turbo_enabled = 0;
        s->turbo_rate = 10;
        s->pair_mask = 1;
        s++;
    }
    repeat_start = 333.3;
    repeat_rate_slow = 333.3;
    repeat_rate_fast = 75.0;
    repeat_rate_extrafast = 33.3;
    ackd = false;
    extrafast_enabled = 1;
    input_ignored = 0;
}

c_input_handler::~c_input_handler()
{
}

void c_input_handler::set_turbo_state(int button, int turbo_enabled)
{
    state[button % num_buttons].turbo_enabled = turbo_enabled ? 1 : 0;
}

int c_input_handler::get_turbo_state(int button)
{
    return state[button % num_buttons].turbo_enabled;
}

void c_input_handler::set_turbo_rate(int button, int rate)
{
    static const int turbo_rate_max = 20;
    static const int turbo_rate_min = 2;
    if (rate > turbo_rate_max)
        rate = turbo_rate_max;
    if (rate < turbo_rate_min)
        rate = turbo_rate_min;
    state[button % num_buttons].turbo_rate = rate;
}

int c_input_handler::get_turbo_rate(int button)
{
    return state[button % num_buttons].turbo_rate;
}

double c_input_handler::get_hold_time(int button)
{
    if (ackd) {
        return 0.0;
    }
    return state[button].ack ? 0.0 : state[button].hold_time;
 }

void c_input_handler::set_repeat_mode(int button, int mode)
{
    state[button].repeat_enable = mode;
}

void c_input_handler::set_button_keymap(int button, int key)
{
    state[button].button_key = key;
}

void c_input_handler::ack_button(int button)
{
    state[button].ack = 1;
}

int c_input_handler::get_key_state(int key)
{
    if (key == 0)
        return 0;
    else
        return GetAsyncKeyState(key) & 0x8000 ? 1 : 0;
}

int c_input_handler::get_joy_state(int joy, int joy_button)
{
    if (joy_button < 0 || joy_button > 31)
        return 0;
    return (controllers.get_state(joy).buttons >> joy_button) & 1;
}

int c_input_handler::get_joy_pov(int joy, int low, int high)
{                    
    int pov = controllers.get_state(joy).pov;
    if (pov < 0)
        return 0;
    if (low < high)
    {
        if (pov >= low && pov <= high)
            return 1;
    }
    else
    {
        if (pov >= low || pov <= high)
            return 1;
    }
    return 0;
}

int c_input_handler::get_joy_axis(int joy, int axis)
{
    signed char threshold = (axis >> 8) & 0xFF;
    int axis_number = axis & 0xFF;
    if (axis_number > AXIS_Z)
        return 0;
    int axis_value = controllers.get_state(joy).axes[axis_number];
    int center_point = axis_value > 32767 ? 32768 : 32767;
    double axis_percent = ((double)(axis_value - center_point) / 32767.0) * 100.0;
    if (threshold > 0 && axis_percent >= threshold)
        return 1;
    else if (threshold < 0 && axis_percent <= threshold)
        return 1;
    else
        return 0;
}

void c_input_handler::ack()
{
    ackd = true;
}

void c_input_handler::set_button_group(int group, std::vector<int> buttons)
{
    groups[group] = std::vector<int>(buttons);
}

int c_input_handler::get_result(int button, bool ack)
{
    if (ackd)
        return 0;
    int result = 0;
    if (groups.find(button) != groups.end()) {
        for (auto b : groups[button]) {
            int r = state[b].ack ? 0 : state[b].state_result;
            if (r && ack) {
                state[b].ack = 1;
            }
            result |= r;
        }
        return result;
    }
    result = state[button].ack ? 0 : state[button].state_result;
    if (result && ack)
        state[button].ack = 1;
    return result;
}

void c_input_handler::set_button_joymap(int button, int joy, int joy_button)
{
    if (joy < 0 || joy_button == -1) return;
    state[button].joy = joy;
    state[button].joy_button = joy_button; 
}

void c_input_handler::set_button_type(int button, int type)
{
    state[button].type = type;
}

c_input_handler::s_binding c_input_handler::get_binding(int button)
{
    auto &s = state[button];
    if (s.joy < 0) {
        return {.key = s.button_key};
    }
    return {.key = s.button_key, .joy = s.joy, .joy_type = s.type, .joy_value = s.joy_button};
}

void c_input_handler::set_binding(int button, const s_binding &binding)
{
    set_button_keymap(button, binding.key);
    set_button_type(button, binding.joy_type);
    state[button].joy = -1;
    set_button_joymap(button, binding.joy, binding.joy_value);
}

void c_input_handler::set_any_inputs(int button, const std::vector<s_binding> &inputs)
{
    state[button].any_inputs = inputs;
}

void c_input_handler::set_all_inputs(int button, const std::vector<s_binding> &inputs)
{
    state[button].all_inputs = inputs;
}

bool c_input_handler::is_active(const s_binding &input)
{
    if (input.joy < 0) {
        return get_key_state(input.key) != 0;
    }
    switch (input.joy_type) {
        case TYPE_BUTTON:
            return get_joy_state(input.joy, input.joy_value) != 0;
        case TYPE_AXIS:
            return get_joy_axis(input.joy, input.joy_value) != 0;
        case TYPE_POV:
            return get_joy_pov(input.joy, input.joy_value & 0xFFFF, (input.joy_value >> 16) & 0xFFFF) != 0;
        default:
            return false;
    }
}

void c_input_handler::poll(double dt, int ignore_input)
{
    controllers.poll();
    ackd = false;
    input_ignored = ignore_input;

    s_state *s = state.get();
    s->pair_mask = 1;
    unsigned char result = 0;
    for (int i = 0; i < num_buttons; i++)
    {
        s->state_prev = s->state_cur;
        if (ignore_input) {
            s->state_cur = 0;
        }
        else {
            s->state_cur = get_key_state(s->button_key);
            if (s->joy >= 0)
            {
                switch (s->type)
                {
                case TYPE_BUTTON:
                    s->state_cur |= get_joy_state(s->joy, s->joy_button);
                    break;
                case TYPE_AXIS:
                    s->state_cur |= get_joy_axis(s->joy, s->joy_button);
                    break;
                case TYPE_POV:
                    s->state_cur |= get_joy_pov(s->joy, s->joy_button & 0xFFFF, (s->joy_button >> 16) & 0xFFFF);
                    break;
                }
            }
            for (auto &input : s->any_inputs) {
                if (is_active(input)) {
                    s->state_cur = 1;
                    break;
                }
            }
            if (!s->all_inputs.empty() &&
                std::ranges::all_of(s->all_inputs, [this](const s_binding &input) { return is_active(input); })) {
                s->state_cur = 1;
            }
        }

        s->state_result = RESULT_NONE;
        if (s->state_cur != s->state_prev) //state has changed
        {
            s->ack = 0;
            if (s->state_cur) //key depressed
                s->state_result |= RESULT_DOWN;
            else
            {
                s->state_result |= RESULT_UP;
            }

            s->hold_time = 0.0;
            s->repeat_count = 0;
            s->repeat_time = repeat_start;
            s->depressed_count = 0;
        }
        if (s->state_cur & s->state_prev) //if key is held down
        {
            s->state_result |= RESULT_DEPRESSED;
            s->hold_time += dt;
            s->depressed_count++;
            if (s->repeat_enable)
            {
                if (s->hold_time >= s->repeat_time)
                {
                    s->state_result |= RESULT_REPEAT;
                    s->ack = 0;
                    s->repeat_count++;
                    if (s->repeat_count > 16 && extrafast_enabled)
                    {
                        s->repeat_time += repeat_rate_extrafast;
                        s->state_result |= RESULT_REPEAT_EXTRAFAST;
                    }
                    else if (s->repeat_count > 1)
                    {
                        s->repeat_time += repeat_rate_fast;
                        s->state_result |= RESULT_REPEAT_FAST;
                    }
                    else
                    {
                        s->repeat_time += repeat_rate_slow;
                        s->state_result |= RESULT_REPEAT_SLOW;
                    }
                }
            }
        }
        s++;
    }
}

uint32_t c_input_handler::get_console_input(const std::vector<s_button_map> &button_map)
{
    for (auto &p : pairs) {
        auto &s1 = state[p.button1];
        auto &s2 = state[p.button2];
        int cur = s1.state_cur | (s2.state_cur << 1);
        int changed = cur ^ p.prev;
        p.prev = cur;
        int hidden = cur & ~p.mask;
        if ((changed & 3) && (hidden & 3)) {
            p.mask ^= 3;
        }
        cur &= p.mask;
        s1.pair_mask = cur & 1 ? 1 : 0;
        s2.pair_mask = cur & 2 ? 1 : 0;
    }

    uint32_t ret = 0;
    for (auto &k : button_map) {
        auto &s = state[k.button];
        if (!s.ack && (s.state_cur & s.pair_mask)) {
            if (!s.turbo_enabled || !(s.depressed_count % s.turbo_rate >= (s.turbo_rate / 2))) {
                ret |= k.mask;
            }
        }
    }
    return ret;
}

std::vector<c_input_handler::s_binding> c_input_handler::get_active_inputs()
{
    std::vector<s_binding> inputs;
    if (input_ignored) {
        return inputs;
    }

    //start after the mouse buttons
    for (int key = VK_BACK; key <= 0xFE; key++) {
        //skip generic shift/ctrl/alt so the left/right-specific keys are reported instead
        if (key >= VK_SHIFT && key <= VK_MENU) {
            continue;
        }
        if (get_key_state(key)) {
            inputs.push_back({.key = key});
        }
    }

    static const int axis_threshold = 33;
    static const struct
    {
        int low;
        int high;
    } pov_ranges[] = {
        {31500, 4500},  //up
        {4500, 13500},  //right
        {13500, 22500}, //down
        {22500, 31500}, //left
    };

    for (int joy = 0; joy < controllers.count(); joy++) {
        if (!controllers.is_connected(joy)) {
            continue;
        }
        for (int button = 0; button < 32; button++) {
            if (get_joy_state(joy, button)) {
                inputs.push_back({.joy = joy, .joy_type = TYPE_BUTTON, .joy_value = button});
            }
        }
        for (int axis = AXIS_X; axis <= AXIS_Z; axis++) {
            for (int threshold : {axis_threshold, -axis_threshold}) {
                int value = (threshold & 0xFF) << 8 | axis;
                if (get_joy_axis(joy, value)) {
                    inputs.push_back({.joy = joy, .joy_type = TYPE_AXIS, .joy_value = value});
                }
            }
        }
        for (auto &r : pov_ranges) {
            if (get_joy_pov(joy, r.low, r.high)) {
                inputs.push_back({.joy = joy, .joy_type = TYPE_POV, .joy_value = r.high << 16 | r.low});
            }
        }
    }
    return inputs;
}
