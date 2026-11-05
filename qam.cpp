module;
#include "d3d11.h"

#define ReleaseCOM(x) { if(x) {x->Release(); x = 0; } }


module nemulator:qam;

import nemulator.buttons;
import input_handler;

extern ID3D11Device *d3dDev;
extern ID3D11DeviceContext *d3dContext;
extern int clientHeight;
extern int clientWidth;
extern std::unique_ptr<c_input_handler> g_ih;

const char *c_qam::c = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";
const double c_qam::scroll_delay = 100.0;
//time constant (ms) for easing the tabs when they're scrolled; it covers ~95% of the distance in 3x this time
const double c_qam::system_scroll_time = 40.0;
//time constant (ms) for moving focus between the letters and the systems
const double c_qam::row_blend_time = 50.0;

//the letters line up with the title below the games, this fraction of the client width in from either side
static constexpr double margin = .05;
//the rest are design pixels (see ui::px).  the panel's top edge sits above the screen, so only its bottom
//corners show
static constexpr double panel_hidden = 14.0;
static constexpr double panel_padding_x = 16.0; //beyond the rows
static constexpr double panel_padding_y = 16.0;
static constexpr double row_inset = 12.0; //rows reach this far past the letters on either side
static constexpr double row_height = 42.0;
static constexpr double row_gap = 6.0;
static constexpr double row_radius = 8.0;
static constexpr double hints_gap = 14.0;
static constexpr double hints_height = 22.0;
static constexpr double shadow_reach = 60.0; //how far below the panel its shadow shows, so it's hidden too
static constexpr double tab_size = 17.0;
static constexpr double tab_gap = 22.0;
static constexpr double letter_size = 17.0;
static constexpr double underline_height = 2.0; //under the system being shown and the selected game's letter
static constexpr double underline_offset = 12.0; //below the middle of the row
static constexpr double letter_underline_width = .5; //of a letter's cell
static constexpr double highlight_padding_x = 9.0; //around the system under the cursor
static constexpr double highlight_height = 30.0;
static constexpr double highlight_radius = 5.0;
static constexpr double hint_size = 16.0;
static constexpr double key_size = 14.0;
//the tab at the top of the screen while the menu is closed
static constexpr double tab_height = 30.0; //below the top of the screen
static constexpr double tab_padding_x = 14.0;
static constexpr double tab_radius = 10.0;
static constexpr double tab_arrow_gap = 8.0;
static constexpr double tab_arrow_width = 9.0;
static constexpr double tab_arrow_height = 5.0;

c_qam::c_qam()
{
    selected = 0;
    scroll_timer = 0.0;
    state = STATE_IDLE;
    focus = 0.0;
    result = RESULT_CANCEL;
    tab_font = nullptr;
    letter_font = nullptr;
    hint_font = nullptr;
    key_font = nullptr;
    row = ROW_CHAR;
    row_blend = 0.0;
    valid_chars = nullptr;
    selected_system = 0;
    active_system = 0;
    tabs_left = 0;
    tabs_right = 0;
    tabs_width = 0;
    system_scroll = 0.0;
    system_scroll_target = 0.0;
    current = -1;
}

c_qam::~c_qam()
{
    delete tab_font;
    delete letter_font;
    delete hint_font;
    delete key_font;
}

void c_qam::activate()
{
    state = STATE_ACTIVATED;
    row = ROW_CHAR;
    row_blend = 0.0;
    result = RESULT_CANCEL;
}
void c_qam::set_valid_chars(int *v)
{
    valid_chars = v;
}

void c_qam::set_systems(const std::vector<std::string> &system_names, int active)
{
    systems.clear();
    for (auto &name : system_names)
        systems.push_back(ui::short_system_name(name));
    selected_system = active;
    active_system = active;
    layout_systems();
}

void c_qam::set_tab(bool visible, const std::string &label)
{
    tab_visible = visible;
    tab_label = label;
}

void c_qam::set_current_char(char ch)
{
    current = char_index(ch);
}

//measures the tabs, which line up with the letters, then scrolls straight to the system being shown
void c_qam::layout_systems()
{
    if (!tab_font)
        return;
    tabs_left = (int)(clientWidth * margin);
    tabs_right = clientWidth - tabs_left;

    system_lefts.clear();
    system_widths.clear();
    int x = 0;
    for (auto &s : systems)
    {
        system_lefts.push_back(x);
        system_widths.push_back(tab_font->measure(s.c_str()));
        x += system_widths.back() + ui::px(tab_gap);
    }
    tabs_width = systems.empty() ? 0 : x - ui::px(tab_gap);

    system_scroll_target = 0.0;
    update_system_scroll_target();
    system_scroll = system_scroll_target;
}

//when the tabs don't all fit, scrolls only as far as needed to keep the one that matters in view: the one
//under the cursor while the systems have focus, otherwise the one being shown
void c_qam::update_system_scroll_target()
{
    int visible_width = tabs_right - tabs_left;
    if (systems.empty() || tabs_width <= visible_width)
    {
        system_scroll_target = 0.0;
        return;
    }
    int shown = state != STATE_IDLE && row == ROW_SYSTEM ? selected_system : active_system;
    //room for the highlight either side
    int left = system_lefts[shown] - ui::px(highlight_padding_x);
    int right = system_lefts[shown] + system_widths[shown] + ui::px(highlight_padding_x);
    if (left < system_scroll_target)
        system_scroll_target = left;
    else if (right > system_scroll_target + visible_width)
        system_scroll_target = right - visible_width;
    system_scroll_target = std::clamp(system_scroll_target, 0.0, (double)(tabs_width - visible_width));
}

void c_qam::init(void *params)
{
    resize();
}

int c_qam::char_index(char ch)
{
    ch = (char)toupper(ch);
    if (ch < 'A')
        return 0;
    if (ch > 'Z')
        ch = 'Z';
    return ch - 64;
}

void c_qam::set_char(char ch)
{
    selected = char_index(ch);
}

void c_qam::load_fonts()
{
    struct s_fonts {
        c_font **font;
        const char *face;
        double size;
    };

    s_fonts fonts[] = {
        {&tab_font, ui::text_face, tab_size},
        {&letter_font, ui::text_face, letter_size},
        {&hint_font, ui::text_face, hint_size},
        {&key_font, ui::text_face, key_size},
    };
    for (auto f : fonts) {
        delete *f.font;
        *f.font = ui::make_font(f.face, f.size);
    }
}

void c_qam::resize()
{
    load_fonts();
    layout_systems();
}

int c_qam::update(double dt, int child_result, void *params)
{
    //easing (rather than a fixed-duration interpolation) keeps the scroll smooth when the
    //target changes mid-scroll, e.g., while left/right is repeating
    update_system_scroll_target();
    system_scroll += (system_scroll_target - system_scroll) * (1.0 - std::exp(-dt / system_scroll_time));
    if (std::abs(system_scroll_target - system_scroll) < .5)
        system_scroll = system_scroll_target;

    double row_target = row == ROW_SYSTEM ? 1.0 : 0.0;
    row_blend += (row_target - row_blend) * (1.0 - std::exp(-dt / row_blend_time));
    if (std::abs(row_target - row_blend) < .01)
        row_blend = row_target;

    if (state == STATE_ACTIVATED)
    {
        scroll_timer = 0.0;
        state = STATE_SCROLL_IN;
        g_ih->disable_extrafast();
    }
    else if (state == STATE_READY)
    {
        int result_mask = c_input_handler::RESULT_DOWN | c_input_handler::RESULT_REPEAT_SLOW | c_input_handler::RESULT_REPEAT_FAST /*| c_input_handler::RESULT_REPEAT_EXTRAFAST*/;
        int num_systems = (int)systems.size();

        if (g_ih->get_result(BUTTON_RIGHT, true) & result_mask)
        {
            if (row == ROW_SYSTEM)
            {
                selected_system = (selected_system + 1) % num_systems;
            }
            else
            {
                do
                {
                    selected = ++selected % 27;
                } while (valid_chars[selected] == 0);
            }
        }
        else if (g_ih->get_result(BUTTON_LEFT, true) & result_mask)
        {
            if (row == ROW_SYSTEM)
            {
                selected_system = (selected_system + num_systems - 1) % num_systems;
            }
            else
            {
                do
                {
                selected--;
                if (selected < 0)
                    selected = 26;
                } while (valid_chars[selected] == 0);
            }
        }
        else if (row == ROW_CHAR && (g_ih->get_result(BUTTON_UP, true) & c_input_handler::RESULT_DOWN))
        {
            row = ROW_SYSTEM;
        }
        else if (row == ROW_SYSTEM && (g_ih->get_result(BUTTON_DOWN, true) & c_input_handler::RESULT_DOWN))
        {
            //leaving the system row without choosing a system keeps the current filter
            selected_system = active_system;
            row = ROW_CHAR;
        }
        else if ((g_ih->get_result(BUTTON_CANCEL, true) & c_input_handler::RESULT_DOWN) ||
                 (g_ih->get_result(BUTTON_DOWN, true) & c_input_handler::RESULT_DOWN) ||
                 (g_ih->get_result(BUTTON_1SELECT, true) & c_input_handler::RESULT_DOWN))
        {
            state = STATE_SCROLL_OUT;
            scroll_timer = 0.0;
            result = RESULT_CANCEL;
        }
        else if ((g_ih->get_result(BUTTON_OK, true) & c_input_handler::RESULT_DOWN))
        {
            result = row == ROW_SYSTEM ? RESULT_SYSTEM : RESULT_CHAR;
            state = STATE_SCROLL_OUT;
            scroll_timer = 0.0;
        }
    }
    else if (state == STATE_IDLE)
    {
        focus = 0.0;
        g_ih->enable_extrafast();
        return child_result;
    }
    else
    {
        scroll_timer += dt;
        if (state == STATE_SCROLL_IN)
        {
            if (scroll_timer >= scroll_delay)
            {
                state = STATE_READY;
                scroll_timer = scroll_delay;
            }
            focus = scroll_timer / scroll_delay;
        }
        else if (state == STATE_SCROLL_OUT)
        {
            if (scroll_timer >= scroll_delay)
            {
                state = STATE_IDLE;
                scroll_timer = scroll_delay;
                focus = 0.0;
                //unless a system was chosen, the cursor goes back to the system being shown
                if (result != RESULT_SYSTEM)
                    selected_system = active_system;
                g_ih->ack();
                if (result == RESULT_CANCEL)
                    return c_task::TASK_RESULT_CANCEL;
                if (result == RESULT_CHAR)
                    *(char*)params = c[selected];
                return c_task::TASK_RESULT_RETURN;
            }
            focus = 1.0 - scroll_timer / scroll_delay;
        }
    }
    if (state == STATE_READY)
        focus = 1.0;
    g_ih->ack();
    return child_result;
}

void c_qam::draw()
{
    //drops down from above the screen, easing in and out, while the tab goes up out of its way
    double eased = (1.0 - std::cos(focus * std::numbers::pi)) / 2.0;
    bool show_tab = tab_visible && eased < 1.0 && !tab_label.empty();
    if ((focus <= 0.0 && !show_tab) || !tab_font || !valid_chars)
        return;
    const ui::s_palette &p = ui::palette();
    const UINT format = DT_SINGLELINE | DT_VCENTER;
    using ui::px;

    ID3D11DepthStencilState *depth_state;
    UINT oldref;
    d3dContext->OMGetDepthStencilState(&depth_state, &oldref);
    if (show_tab)
        draw_tab(1.0 - eased);
    if (focus <= 0.0)
    {
        d3dContext->OMSetDepthStencilState(depth_state, oldref);
        ReleaseCOM(depth_state);
        return;
    }

    int panel_height = px(panel_hidden) + px(panel_padding_y) * 2 + px(row_height) * 2 + px(row_gap) +
                       px(hints_gap) + px(hints_height);
    int top = -px(panel_hidden) - (int)((1.0 - eased) * (panel_height + px(shadow_reach)));

    int left = (int)(clientWidth * margin);
    int right = clientWidth - left;
    int row_left = left - px(row_inset);
    int row_right = right + px(row_inset);
    ui::draw_panel(row_left - px(panel_padding_x), top, row_right + px(panel_padding_x), top + panel_height);

    int systems_top = top + px(panel_hidden) + px(panel_padding_y);
    int letters_top = systems_top + px(row_height) + px(row_gap);
    int hints_center = letters_top + px(row_height) + px(hints_gap) + px(hints_height) / 2;
    double systems_focus = row_blend; //how much each row has focus, from 0 to 1
    double letters_focus = 1.0 - row_blend;

    //the row with focus is highlighted like a menu's selected row, and the cursor is on the accent color
    ui::draw_rect(row_left, systems_top, row_right, systems_top + px(row_height), px(row_radius),
                  ui::faded(p.row_focus, systems_focus));
    ui::draw_rect(row_left, letters_top, row_right, letters_top + px(row_height), px(row_radius),
                  ui::faded(p.row_focus, letters_focus));

    //the systems, scrolled when they don't all fit
    int systems_center = systems_top + px(row_height) / 2;
    int underline_top = systems_center + px(underline_offset);
    int tabs_x = tabs_left - (int)system_scroll;
    for (int i = 0; i < (int)systems.size(); i++)
    {
        int x = tabs_x + system_lefts[i];
        int w = system_widths[i];
        //a tab that's partly hidden would run off the panel
        if (x < tabs_left - 1 || x + w > tabs_right + 1)
            continue;
        RECT r = {x, systems_top, x + w, systems_top + px(row_height)};
        s_color color = i == active_system ? p.text : p.text_muted;
        if (i == selected_system && systems_focus > 0.0)
        {
            int pad = px(highlight_padding_x);
            int half = px(highlight_height) / 2;
            ui::draw_rect(x - pad, systems_center - half, x + w + pad, systems_center + half, px(highlight_radius),
                          ui::faded(p.accent, systems_focus));
            tab_font->draw(systems[i].c_str(), r, format | DT_LEFT, ui::faded(color, 1.0 - systems_focus));
            tab_font->draw(systems[i].c_str(), r, format | DT_LEFT, ui::faded(p.on_accent, systems_focus));
        }
        else
        {
            tab_font->draw(systems[i].c_str(), r, format | DT_LEFT, color);
            if (i == active_system)
                ui::draw_rect(x, underline_top, x + w, underline_top + px(underline_height), 0.0, p.accent);
        }
    }

    //the letters
    int letters_center = letters_top + px(row_height) / 2;
    underline_top = letters_center + px(underline_offset);
    double cell_width = (right - left) / 27.0;
    char letter[2] = {0, 0};
    for (int i = 0; i < 27; i++)
    {
        letter[0] = c[i];
        int cell_left = left + (int)(cell_width * i);
        int cell_right = left + (int)(cell_width * (i + 1));
        RECT r = {cell_left, letters_top, cell_right, letters_top + px(row_height)};
        s_color color = i == current ? p.text : valid_chars[i] ? p.text_muted : p.text_disabled;
        if (i == selected && letters_focus > 0.0)
        {
            int half = px(highlight_height) / 2;
            ui::draw_rect(cell_left + 1, letters_center - half, cell_right - 1, letters_center + half,
                          px(highlight_radius), ui::faded(p.accent, letters_focus));
            letter_font->draw(letter, r, format | DT_CENTER, ui::faded(color, 1.0 - letters_focus));
            letter_font->draw(letter, r, format | DT_CENTER, ui::faded(p.on_accent, letters_focus));
        }
        else
        {
            letter_font->draw(letter, r, format | DT_CENTER, color);
            if (i == current)
            {
                int underline_half = (int)(cell_width * letter_underline_width / 2.0);
                int center = (cell_left + cell_right) / 2;
                ui::draw_rect(center - underline_half, underline_top, center + underline_half,
                              underline_top + px(underline_height), 0.0, p.accent);
            }
        }
    }

    static const std::vector<ui::s_hint> system_hints = {
        {"Left/Right", "System"}, {"Down", "Letters"}, {"Enter", "Show"}, {"Esc", "Back"}};
    static const std::vector<ui::s_hint> letter_hints = {
        {"Left/Right", "Letter"}, {"Up", "Systems"}, {"Enter", "Jump"}, {"Esc", "Back"}};
    ui::draw_hints(key_font, hint_font, row == ROW_SYSTEM ? system_hints : letter_hints, left, hints_center);

    d3dContext->OMSetDepthStencilState(depth_state, oldref);
    ReleaseCOM(depth_state);
}

//a small tab hanging from the top of the screen, like the bottom of the panel, with the system being shown
//and an arrow pointing down.  alpha fades it out as the panel comes down, and it slides up as it goes
void c_qam::draw_tab(double alpha)
{
    using ui::px;
    const ui::s_palette &p = ui::palette();
    int label_width = hint_font->measure(tab_label.c_str());
    int width = px(tab_padding_x) * 2 + label_width + px(tab_arrow_gap) + px(tab_arrow_width);
    int left = (clientWidth - width) / 2;
    int right = left + width;
    int shift = (int)((1.0 - alpha) * px(tab_height));
    int top = -px(panel_hidden) - shift;
    int bottom = px(tab_height) - shift;

    ui::draw_rect(left, top, right, bottom, px(tab_radius), ui::faded(p.panel_border, alpha));
    int border = (std::max)(ui::px(1.0), 1);
    ui::draw_rect(left + border, top + border, right - border, bottom - border, px(tab_radius) - border,
                  ui::faded(p.panel, alpha));

    int center = bottom - px(tab_height) / 2;
    RECT r = {left + px(tab_padding_x), center - px(tab_height) / 2, right, center + px(tab_height) / 2};
    hint_font->draw(tab_label.c_str(), r, DT_LEFT | DT_VCENTER | DT_SINGLELINE, ui::faded(p.text_muted, alpha));
    int arrow_left = left + px(tab_padding_x) + label_width + px(tab_arrow_gap);
    int arrow_top = center - px(tab_arrow_height) / 2 + 1;
    ui::draw_down_arrow(arrow_left, arrow_top, arrow_left + px(tab_arrow_width), arrow_top + px(tab_arrow_height),
                        ui::faded(p.text_muted, alpha));
}
