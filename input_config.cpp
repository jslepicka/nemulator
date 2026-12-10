module;
#include "windows.h"
#include "d3d11.h"

#define ReleaseCOM(x) { if(x) {x->Release(); x = 0; } }

module nemulator:input_config;

import system;
import config;
import nemulator.buttons;
import input_handler;

extern ID3D11Device *d3dDev;
extern ID3D11DeviceContext *d3dContext;
extern int clientHeight;
extern int clientWidth;
extern std::unique_ptr<c_input_handler> g_ih;
extern c_config *config;

void c_input_bindings::init(const std::map<int, s_config_name> &names)
{
    config_names = names;
    defaults.clear();
    for (int button = 0; button < BUTTON_COUNT; button++) {
        defaults.push_back(g_ih->get_binding(button));
    }

    for (auto &si : system_registry::get_registry()) {
        auto &identifier = si.get_input_identifier();
        if (system_buttons.contains(identifier)) {
            continue;
        }
        auto &buttons = system_buttons[identifier];
        for (auto &b : si.button_map) {
            if (config_names.contains(b.button)) {
                buttons.push_back(b.button);
                load(identifier, b.button);
            }
        }

        //auto-fire buttons aren't console inputs, so a system lists them separately.  they have no
        //default assignment; they do nothing until the user assigns one
        for (int player2 = 0; player2 < 2; player2++) {
            for (auto &t : si.turbo_buttons) {
                uint32_t base = player2 ? get_player2_button(t) : t;
                uint32_t turbo = base == BUTTON_COUNT ? BUTTON_COUNT : get_turbo_button(base);
                //only for buttons the system actually has
                if (turbo == BUTTON_COUNT || !config_names.contains(turbo) ||
                    !std::ranges::contains(si.button_map, base, &s_button_map::button)) {
                    continue;
                }
                buttons.push_back(turbo);
                load(identifier, turbo);
            }
        }
    }

    init_general();
}

void c_input_bindings::init_general()
{
    for (int button : {BUTTON_HOME}) {
        if (!config_names.contains(button)) {
            continue;
        }
        system_buttons[general_identifier].push_back(button);
        load(general_identifier, button);
        //these aren't applied when a game starts, so put them into effect now
        g_ih->set_binding(button, get(general_identifier, button));
    }
}

//e.g., nes.joy1.a, nes.joy1.joy.a.device, nes.joy1.joy.a.type, and nes.joy1.joy.a
c_input_bindings::s_config_keys c_input_bindings::get_config_keys(const std::string &identifier, int button)
{
    auto &name = config_names.at(button);
    std::string joy = identifier + "." + name.base + ".joy." + name.name;
    return {
        .key = identifier + "." + name.base + "." + name.name,
        .device = joy + ".device",
        .type = joy + ".type",
        .joy = joy,
    };
}

//keyboard and joystick keys are independent, so either can be missing to use the default
void c_input_bindings::load(const std::string &identifier, int button)
{
    auto keys = get_config_keys(identifier, button);
    auto binding = defaults[button];
    std::string value;
    if (config->get_string(keys.key, &value)) {
        binding.key = config->get_int(keys.key, 0);
    }
    if (config->get_string(keys.device, &value)) {
        binding.joy = config->get_int(keys.device, -1);
        binding.joy_type = c_input_handler::TYPE_BUTTON;
        binding.joy_value = 0;
        if (binding.joy >= 0) {
            binding.joy_type = config->get_int(keys.type, c_input_handler::TYPE_BUTTON);
            binding.joy_value = config->get_int(keys.joy, 0);
        }
    }
    if (binding != defaults[button]) {
        system_bindings[identifier][button] = binding;
    }
}

//removes all of a system's keys from nemulator.ini, then appends the parts of each assignment that
//differ from the defaults
bool c_input_bindings::save(const std::string &identifier)
{
    std::vector<std::string> remove;
    std::vector<std::pair<std::string, std::string>> append;
    auto system = system_bindings.find(identifier);
    for (int button : system_buttons[identifier]) {
        auto keys = get_config_keys(identifier, button);
        remove.insert(remove.end(), {keys.key, keys.device, keys.type, keys.joy});
        if (system == system_bindings.end() || !system->second.contains(button)) {
            continue;
        }
        auto &b = system->second[button];
        auto &d = defaults[button];
        if (b.key != d.key) {
            append.push_back({keys.key, std::format("0x{:02X}", b.key)});
        }
        if (b.joy != d.joy || b.joy_type != d.joy_type || b.joy_value != d.joy_value) {
            append.push_back({keys.device, std::to_string(b.joy)});
            if (b.joy >= 0) {
                append.push_back({keys.type, std::to_string(b.joy_type)});
                append.push_back({keys.joy, b.joy_type == c_input_handler::TYPE_BUTTON
                                                ? std::to_string(b.joy_value)
                                                : std::format("0x{:X}", b.joy_value)});
            }
        }
    }
    return config->update_config_file(remove, append);
}

c_input_bindings::s_binding c_input_bindings::get(const std::string &identifier, int button)
{
    auto system = system_bindings.find(identifier);
    if (system != system_bindings.end()) {
        auto binding = system->second.find(button);
        if (binding != system->second.end()) {
            return binding->second;
        }
    }
    return defaults[button];
}

bool c_input_bindings::set(const std::string &identifier, int button, const s_binding &binding)
{
    if (binding == defaults[button]) {
        system_bindings[identifier].erase(button);
    }
    else {
        system_bindings[identifier][button] = binding;
    }
    //general buttons aren't tied to a game, so they take effect immediately
    if (identifier == general_identifier) {
        g_ih->set_binding(button, binding);
    }
    return save(identifier);
}

bool c_input_bindings::reset(const std::string &identifier)
{
    system_bindings.erase(identifier);
    if (identifier == general_identifier) {
        for (int button : system_buttons[general_identifier]) {
            g_ih->set_binding(button, get(general_identifier, button));
        }
    }
    return save(identifier);
}

//the system's own list is used rather than its button map, so that buttons which aren't console
//inputs - the turbo toggles - are applied too
void c_input_bindings::apply(const std::string &identifier)
{
    for (int button : system_buttons[identifier]) {
        g_ih->set_binding(button, get(identifier, button));
    }
}

void c_input_bindings::restore(const std::string &identifier)
{
    for (int button : system_buttons[identifier]) {
        g_ih->set_binding(button, defaults[button]);
    }
}

c_input_config::~c_input_config()
{
    g_ih->disable_input_detection();
}

void c_input_config::init(void *params)
{
    bindings = (c_input_bindings *)params;
    panel.load_fonts();
    g_ih->enable_input_detection();

    for (auto &si : system_registry::get_registry()) {
        //systems that share an input configuration are listed once
        if (std::ranges::contains(systems, si.get_input_identifier(), &s_system::identifier)) {
            continue;
        }
        s_system system = {
            .label = si.input_info.name,
            .identifier = si.get_input_identifier(),
            .is_arcade = si.is_arcade,
        };
        if (system.label.empty()) {
            system.label = si.title.empty() ? si.name : si.title;
        }
        for (auto &b : si.button_map) {
            if (b.name) {
                system.buttons.push_back({(int)b.button, b.name});
            }
        }
        //turbo toggles are listed alphabetically, at the end of their own player's buttons
        std::vector<s_button_row> turbo_rows;
        for (int player2 = 0; player2 < 2; player2++) {
            for (auto &t : si.turbo_buttons) {
                uint32_t base = player2 ? get_player2_button(t) : t;
                uint32_t turbo = base == BUTTON_COUNT ? BUTTON_COUNT : get_turbo_button(base);
                if (turbo == BUTTON_COUNT) {
                    continue;
                }
                auto row = std::ranges::find(system.buttons, (int)base, &s_button_row::button);
                if (row != system.buttons.end()) {
                    turbo_rows.push_back({(int)turbo, row->label + " turbo toggle"});
                }
            }
        }
        //the stable sort by player below keeps this order within each player
        std::ranges::sort(turbo_rows, {}, &s_button_row::label);
        system.buttons.insert(system.buttons.end(), turbo_rows.begin(), turbo_rows.end());
        std::ranges::stable_sort(system.buttons, {}, [](const s_button_row &b) { return get_display_order(b.button); });
        systems.push_back(system);
    }

    //buttons that apply everywhere, rather than to one system
    s_system general = {
        .label = "General",
        .identifier = c_input_bindings::general_identifier,
        .is_arcade = 0,
        .order = 0,
    };
    general.buttons.push_back({BUTTON_HOME, "Return to menu"});
    systems.push_back(general);

    std::ranges::stable_sort(systems, [](const s_system &a, const s_system &b) {
        return std::tie(a.order, a.is_arcade, a.label) < std::tie(b.order, b.is_arcade, b.label);
    });
}

void c_input_config::resize()
{
    panel.load_fonts();
}

int c_input_config::update(double dt, int child_result, void *params)
{
    const int nav_mask = c_input_handler::RESULT_DOWN | c_input_handler::RESULT_REPEAT;

    switch (state) {
        case STATE_SYSTEMS:
            if (int down = g_ih->get_result(BUTTON_DOWN, true) & nav_mask) {
                move_selection(selected_system, (int)systems.size(), 1, down);
            }
            else if (int up = g_ih->get_result(BUTTON_UP, true) & nav_mask) {
                move_selection(selected_system, (int)systems.size(), -1, up);
            }
            else if (g_ih->get_result(BUTTON_OK, true) & c_input_handler::RESULT_DOWN) {
                if (!systems[selected_system].buttons.empty()) {
                    selected_button = 0;
                    column = COLUMN_KEYBOARD;
                    confirm_reset = false;
                    state = STATE_BUTTONS;
                }
            }
            else if (g_ih->get_result(BUTTON_CANCEL, true) & c_input_handler::RESULT_DOWN) {
                dead = true;
                g_ih->ack();
                return c_task::TASK_RESULT_CANCEL;
            }
            break;
        case STATE_BUTTONS: {
            auto &system = systems[selected_system];
            //the reset row follows the buttons
            int reset_row = (int)system.buttons.size();
            if (int down = g_ih->get_result(BUTTON_DOWN, true) & nav_mask) {
                move_selection(selected_button, reset_row + 1, 1, down);
                confirm_reset = false;
            }
            else if (int up = g_ih->get_result(BUTTON_UP, true) & nav_mask) {
                move_selection(selected_button, reset_row + 1, -1, up);
                confirm_reset = false;
            }
            else if ((g_ih->get_result(BUTTON_LEFT, true) | g_ih->get_result(BUTTON_RIGHT, true)) &
                     c_input_handler::RESULT_DOWN) {
                column = column == COLUMN_KEYBOARD ? COLUMN_JOYPAD : COLUMN_KEYBOARD;
                confirm_reset = false;
            }
            else if (g_ih->get_result(BUTTON_OK, true) & c_input_handler::RESULT_DOWN) {
                if (selected_button < reset_row) {
                    held_inputs = g_ih->get_active_inputs();
                    listen_timer = LISTEN_TIMEOUT;
                    state = STATE_LISTEN;
                }
                else if (!confirm_reset) {
                    //resetting requires a second press
                    confirm_reset = true;
                }
                else {
                    save_failed = !bindings->reset(system.identifier);
                    confirm_reset = false;
                }
            }
            else if (g_ih->get_result(BUTTON_CANCEL, true) & c_input_handler::RESULT_DOWN) {
                confirm_reset = false;
                state = STATE_SYSTEMS;
            }
            break;
        }
        case STATE_LISTEN:
            listen(dt);
            break;
        case STATE_RELEASE:
            //the input handler may not have seen the press yet, so keep acking until it's released to
            //prevent it from also being handled as a menu action
            if (!std::ranges::contains(g_ih->get_active_inputs(), release_input)) {
                state = STATE_BUTTONS;
            }
            break;
    }

    update_scroll(system_scroll, selected_system);
    update_scroll(button_scroll, selected_button);
    g_ih->ack();
    return c_task::TASK_RESULT_NONE;
}

void c_input_config::listen(double dt)
{
    auto &system = systems[selected_system];
    int button = system.buttons[selected_button].button;
    auto active = g_ih->get_active_inputs();

    auto assign = [&](const s_binding &input) {
        auto binding = bindings->get(system.identifier, button);
        if (column == COLUMN_KEYBOARD) {
            binding.key = input.key;
        }
        else {
            binding.joy = input.joy;
            binding.joy_type = input.joy_type;
            binding.joy_value = input.joy_value;
        }
        save_failed = !bindings->set(system.identifier, button, binding);
    };

    //inputs that were held when listening started (e.g., the button that started it) are
    //ignored until they've been released
    std::erase_if(held_inputs, [&](const s_binding &input) { return !std::ranges::contains(active, input); });

    for (auto &input : active) {
        if (std::ranges::contains(held_inputs, input)) {
            continue;
        }
        bool is_key = input.joy < 0;
        if (is_key && input.key == VK_ESCAPE) {
            //cancel
        }
        else if (is_key && (input.key == VK_DELETE || input.key == VK_BACK)) {
            assign({});
        }
        else if (is_key == (column == COLUMN_KEYBOARD)) {
            assign(input);
        }
        else {
            continue;
        }
        release_input = input;
        state = STATE_RELEASE;
        return;
    }

    listen_timer -= dt;
    if (listen_timer <= 0.0) {
        state = STATE_BUTTONS;
    }
}

//wraps only on a new press so that holding a direction stops at the ends of the list
void c_input_config::move_selection(int &selected, int count, int delta, int result)
{
    int next = selected + delta;
    if (next < 0 || next >= count) {
        if (!(result & c_input_handler::RESULT_DOWN)) {
            return;
        }
        next = (next + count) % count;
    }
    selected = next;
}

void c_input_config::update_scroll(int &scroll, int selected)
{
    if (selected < scroll) {
        scroll = selected;
    }
    else if (selected >= scroll + VISIBLE_ROWS) {
        scroll = selected - VISIBLE_ROWS + 1;
    }
}

//directions first, then the remaining buttons in system order, then that player's turbo toggles,
//then the same again for player 2
int c_input_config::get_display_order(int button)
{
    switch (button) {
        case BUTTON_1UP:
            return 0;
        case BUTTON_1DOWN:
            return 1;
        case BUTTON_1LEFT:
            return 2;
        case BUTTON_1RIGHT:
            return 3;
        case BUTTON_1A_TURBO:
        case BUTTON_1B_TURBO:
        case BUTTON_1C_TURBO:
            return 5;
        case BUTTON_2UP:
            return 6;
        case BUTTON_2DOWN:
            return 7;
        case BUTTON_2LEFT:
            return 8;
        case BUTTON_2RIGHT:
            return 9;
        case BUTTON_2A:
        case BUTTON_2B:
        case BUTTON_2C:
        case BUTTON_2SELECT:
        case BUTTON_2START:
            return 10;
        case BUTTON_2A_TURBO:
        case BUTTON_2B_TURBO:
        case BUTTON_2C_TURBO:
            return 11;
        default:
            return 4;
    }
}

std::string c_input_config::get_key_name(int key)
{
    if (key == 0) {
        return "-";
    }
    UINT scan_code = MapVirtualKey(key, MAPVK_VK_TO_VSC);
    switch (key) {
        //these share scan codes with other keys (mostly on the numpad) and need the extended bit set
        case VK_LEFT:
        case VK_UP:
        case VK_RIGHT:
        case VK_DOWN:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_END:
        case VK_HOME:
        case VK_INSERT:
        case VK_DELETE:
        case VK_DIVIDE:
        case VK_NUMLOCK:
        case VK_RCONTROL:
        case VK_RMENU:
        case VK_LWIN:
        case VK_RWIN:
        case VK_APPS:
            scan_code |= 0x100;
            break;
    }
    char name[64];
    if (scan_code && GetKeyNameText(scan_code << 16, name, (int)sizeof(name)) > 0) {
        return name;
    }
    return std::format("0x{:02X}", key);
}

std::string c_input_config::get_joy_name(const s_binding &binding)
{
    if (binding.joy < 0) {
        return "-";
    }
    std::string name = "Joy " + std::to_string(binding.joy + 1) + " ";
    switch (binding.joy_type) {
        case c_input_handler::TYPE_AXIS: {
            static const char *axes[] = {"X", "Y", "Z"};
            int axis = binding.joy_value & 0xFF;
            signed char threshold = (binding.joy_value >> 8) & 0xFF;
            return name + (axis < 3 ? axes[axis] : "?") + (threshold < 0 ? "-" : "+");
        }
        case c_input_handler::TYPE_POV: {
            //name the direction closest to the center of the range
            static const char *directions[] = {"Up", "Right", "Down", "Left"};
            int low = binding.joy_value & 0xFFFF;
            int high = (binding.joy_value >> 16) & 0xFFFF;
            if (high < low) {
                high += 36000;
            }
            int center = ((low + high) / 2) % 36000;
            return name + "POV " + directions[((center + 4500) / 9000) % 4];
        }
        default:
            return name + "Button " + std::to_string(binding.joy_value + 1);
    }
}

void c_input_config::draw()
{
    ID3D11DepthStencilState *depth_state;
    UINT oldref;
    d3dContext->OMGetDepthStencilState(&depth_state, &oldref);

    if (state == STATE_SYSTEMS) {
        draw_systems();
    }
    else {
        draw_buttons();
    }

    d3dContext->OMSetDepthStencilState(depth_state, oldref);
    ReleaseCOM(depth_state);
}

void c_input_config::draw_systems()
{
    const ui::s_palette &p = ui::palette();
    const UINT format = DT_VCENTER | DT_SINGLELINE;
    std::string note = save_failed ? "Unable to save to nemulator.ini" : "";
    int count = (std::min)(VISIBLE_ROWS, (int)systems.size());
    auto l = panel.layout(SYSTEMS_WIDTH, true, true, count, !note.empty(), ROW_HEIGHT);
    panel.draw_panel(l, "Settings", "Input");

    for (int row = 0; row < count; row++) {
        int i = system_scroll + row;
        bool selected = i == selected_system;
        panel.draw_row(l, row, selected);
        RECT r = panel.row_rect(l, row);
        r.left = l.content_left;
        r.right = l.content_right;
        panel.row_font->draw(systems[i].label.c_str(), r, format | DT_LEFT, selected ? p.row_focus_text : p.row_text);
    }

    if (!note.empty()) {
        RECT r = {l.content_left, l.note_top, l.content_right, l.note_top + ui::px(20.0)};
        panel.note_font->draw(note.c_str(), r, format | DT_LEFT, p.note);
    }
    static const std::vector<ui::s_hint> hints = {{"Enter", "Select"}, {"Esc", "Back"}};
    panel.draw_hints(l, hints);
}

void c_input_config::draw_buttons()
{
    using ui::px;
    const ui::s_palette &p = ui::palette();
    const UINT format = DT_VCENTER | DT_SINGLELINE;
    auto &system = systems[selected_system];
    int reset_row = (int)system.buttons.size();

    std::string note;
    s_color note_color = p.note;
    if (state == STATE_LISTEN) {
        int seconds = (int)std::ceil(listen_timer / 1000.0);
        note = std::string(column == COLUMN_KEYBOARD ? "Press a key" : "Press a joypad button or direction") +
               " for " + system.buttons[selected_button].label + " (" + std::to_string(seconds) + ")";
        note_color = p.text;
    }
    else if (save_failed) {
        note = "Unable to save to nemulator.ini";
    }

    int count = (std::min)(VISIBLE_ROWS, reset_row + 1);
    auto l = panel.layout(BUTTONS_WIDTH, true, true, count, !note.empty(), ROW_HEIGHT, HEADINGS_HEIGHT);
    panel.draw_panel(l, "Input", system.label);

    int width = l.content_right - l.content_left;
    int keyboard_left = l.content_left + (int)(width * KEYBOARD_LEFT);
    int joypad_left = l.content_left + (int)(width * JOYPAD_LEFT);
    int columns[2][2] = {{keyboard_left, joypad_left}, {joypad_left, l.content_right}};

    RECT headings = {0, l.extra_top, 0, l.extra_top + px(HEADINGS_HEIGHT)};
    const char *heading_labels[2] = {"Keyboard", "Joypad"};
    for (int c = 0; c < 2; c++) {
        headings.left = columns[c][0];
        headings.right = columns[c][1];
        panel.parent_font->draw(heading_labels[c], headings, DT_TOP | DT_CENTER | DT_SINGLELINE, p.row_value);
    }

    for (int row = 0; row < count; row++) {
        int i = button_scroll + row;
        bool selected = i == selected_button;
        panel.draw_row(l, row, selected);
        RECT r = panel.row_rect(l, row);
        r.left = l.content_left;
        r.right = l.content_right;
        s_color label_color = selected ? p.row_focus_text : p.row_text;
        if (i == reset_row) {
            const char *label = confirm_reset ? "Press again to reset to defaults" : "Reset to defaults";
            panel.row_font->draw(label, r, format | DT_LEFT, label_color);
            continue;
        }

        auto &button = system.buttons[i];
        RECT label_rect = r;
        label_rect.right = keyboard_left;
        panel.row_font->draw(button.label.c_str(), label_rect, format | DT_LEFT, label_color);

        auto binding = bindings->get(system.identifier, button.button);
        std::string texts[2] = {get_key_name(binding.key), get_joy_name(binding)};
        for (int c = 0; c < 2; c++) {
            RECT cell = {columns[c][0], r.top, columns[c][1], r.bottom};
            bool cell_selected = selected && c == column;
            if (cell_selected && state == STATE_LISTEN) {
                texts[c] = "...";
            }
            if (cell_selected) {
                //the cell Enter assigns, on the accent color like the quick access menu's cursor
                int center = (r.top + r.bottom) / 2;
                int half = px(CELL_HEIGHT) / 2;
                ui::draw_rect(cell.left + px(CELL_PADDING), center - half, cell.right - px(CELL_PADDING),
                              center + half, px(p.pill_radius), p.accent);
            }
            panel.value_font->draw(texts[c].c_str(), cell, format | DT_CENTER,
                                   cell_selected ? p.on_accent : selected ? p.row_focus_value : p.row_value);
        }
    }

    if (!note.empty()) {
        RECT r = {l.content_left, l.note_top, l.content_right, l.note_top + px(20.0)};
        panel.note_font->draw(note.c_str(), r, format | DT_LEFT, note_color);
    }

    static const std::vector<ui::s_hint> listen_hints = {{"Del", "Clear"}, {"Esc", "Cancel"}};
    static const std::vector<ui::s_hint> reset_hints = {{"Enter", "Reset"}, {"Esc", "Back"}};
    static const std::vector<ui::s_hint> button_hints = {
        {"Enter", "Assign"}, {"Left/Right", "Keyboard/joypad"}, {"Esc", "Back"}};
    panel.draw_hints(l, state == STATE_LISTEN         ? listen_hints
                        : selected_button == reset_row ? reset_hints
                                                       : button_hints);
}
