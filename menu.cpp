module;

#include "d3d11.h"

#define ReleaseCOM(x) { if(x) {x->Release(); x = 0; } }

module nemulator.menu;
import nemulator.buttons;
import input_handler;

extern int clientHeight;
extern int clientWidth;
extern ID3D11Device *d3dDev;
extern ID3D11DeviceContext *d3dContext;
extern std::unique_ptr<c_input_handler> g_ih;

//design pixels (see ui::px)
static constexpr double panel_padding = 28.0;
static constexpr double text_inset = 16.0; //text is inset from the rows' edges, and the header lines up with it
static constexpr double parent_height = 20.0;
static constexpr double title_height = 42.0;
static constexpr double header_gap = 20.0;
static constexpr double row_gap = 4.0;
static constexpr double note_gap = 12.0;
static constexpr double note_height = 20.0;
static constexpr double hints_gap = 20.0;
static constexpr double hints_height = 22.0;
static constexpr double value_arrow_gap = 12.0; //between the selected value and the arrows either side
static constexpr double slider_width = 130.0; //left of a value that has one
static constexpr double slider_height = 4.0;
static constexpr double menu_width = 420.0;
static constexpr double options_menu_width = 600.0;

c_menu_panel::c_menu_panel()
{
}

c_menu_panel::~c_menu_panel()
{
    delete row_font;
    delete value_font;
    delete icon_font;
    delete title_font;
    delete parent_font;
    delete note_font;
    delete hint_font;
    delete key_font;
}

void c_menu_panel::load_fonts()
{
    struct s_fonts
    {
        c_font **font;
        const char *face;
        double size;
        int weight = 0;
    };

    s_fonts fonts[] = {
        {&row_font, ui::text_face, 21.0},
        {&value_font, ui::text_face, 18.0},
        {&icon_font, ui::icon_face, 17.0},
        {&title_font, ui::display_face, 34.0, ui::display_weight},
        {&parent_font, ui::text_face, 15.0},
        {&note_font, ui::text_face, 15.0},
        {&hint_font, ui::text_face, 16.0},
        {&key_font, ui::text_face, 14.0},
    };

    for (auto f : fonts)
    {
        delete *f.font;
        *f.font = ui::make_font(f.face, f.size, f.weight);
    }
}

c_menu_panel::s_layout c_menu_panel::layout(double width, bool has_header, bool has_parent, int num_rows,
                                            bool has_note, double row_height, double extra)
{
    using ui::px;
    s_layout l = {};
    int padding = px(panel_padding);
    int height = padding;
    if (has_header)
        height += (has_parent ? px(parent_height) : 0) + px(title_height) + px(header_gap);
    int extra_offset = height;
    height += px(extra);
    int rows_offset = height;
    l.row_height = px(row_height);
    l.row_pitch = l.row_height + px(row_gap);
    height += num_rows > 0 ? l.row_pitch * num_rows - px(row_gap) : 0;
    int note_offset = height + px(note_gap);
    if (has_note)
        height += px(note_gap) + px(note_height);
    int hints_offset = height + px(hints_gap);
    height += px(hints_gap) + px(hints_height) + padding;

    int panel_width = (std::min)(px(width), clientWidth - px(panel_padding) * 2);
    l.left = (clientWidth - panel_width) / 2;
    l.right = l.left + panel_width;
    l.top = (std::max)((clientHeight - height) / 2, 0);
    l.bottom = l.top + height;
    l.extra_top = l.top + extra_offset;
    l.rows_top = l.top + rows_offset;
    l.content_left = l.left + padding + px(text_inset);
    l.content_right = l.right - padding - px(text_inset);
    l.note_top = l.top + note_offset;
    l.hints_center = l.top + hints_offset + px(hints_height) / 2;
    return l;
}

void c_menu_panel::draw_panel(const s_layout &l, const std::string &parent, const std::string &title)
{
    using ui::px;
    const ui::s_palette &p = ui::palette();
    ui::draw_panel(l.left, l.top, l.right, l.bottom);

    if (title.empty())
        return;
    int y = l.top + px(panel_padding);
    if (!parent.empty())
    {
        RECT r = {l.content_left, y, l.content_right, y + px(parent_height)};
        parent_font->draw(parent.c_str(), r, DT_LEFT | DT_VCENTER | DT_SINGLELINE, p.row_value);
        y += px(parent_height);
    }
    RECT r = {l.content_left, y, l.content_right, y + px(title_height)};
    title_font->draw(title.c_str(), r, DT_LEFT | DT_VCENTER | DT_SINGLELINE, p.text);
}

RECT c_menu_panel::row_rect(const s_layout &l, int row)
{
    int top = l.rows_top + l.row_pitch * row;
    int padding = ui::px(panel_padding);
    return {l.left + padding, top, l.right - padding, top + l.row_height};
}

void c_menu_panel::draw_row(const s_layout &l, int row, bool selected)
{
    if (!selected)
        return;
    RECT r = row_rect(l, row);
    ui::draw_rect(r.left, r.top, r.right, r.bottom, ui::px(ui::palette().row_radius), ui::palette().row_focus);
}

void c_menu_panel::draw_hints(const s_layout &l, const std::vector<ui::s_hint> &hints)
{
    ui::draw_hints(key_font, hint_font, hints, l.content_left, l.hints_center);
}

c_menu::c_menu()
{
    menu_items = NULL;
    selected_item = 0;
}

c_menu::~c_menu()
{
    for (int i = 0; i < menu_items->num_items; i++)
        delete[] menu_items->items[i];
    if (menu_items->items)
        delete[] menu_items->items;
    if (menu_items)
        delete menu_items;
}

void c_menu::init(void *params)
{
    s_menu_items *passed_menu_items = (s_menu_items*)params;
    menu_items = new s_menu_items();
    menu_items->num_items = passed_menu_items->num_items;
    menu_items->items = new char*[menu_items->num_items];

    for (int i = 0; i < menu_items->num_items; i++)
    {
        int len = (int)strlen(passed_menu_items->items[i]);
        menu_items->items[i] = new char[len+1];
        strcpy(menu_items->items[i], passed_menu_items->items[i]);
    }
    if (passed_menu_items->title)
        title = passed_menu_items->title;
    if (passed_menu_items->parent)
        parent = passed_menu_items->parent;
    selected_item = passed_menu_items->selected;
    if (selected_item < 0 || selected_item >= menu_items->num_items)
        selected_item = 0;
    panel.load_fonts();
}

void c_menu::draw()
{
    const ui::s_palette &p = ui::palette();
    ID3D11DepthStencilState *depth_state;
    UINT oldref;
    d3dContext->OMGetDepthStencilState(&depth_state, &oldref);

    auto l = panel.layout(menu_width, !title.empty(), !parent.empty(), menu_items->num_items, false);
    panel.draw_panel(l, parent, title);
    for (int i = 0; i < menu_items->num_items; i++)
    {
        bool selected = i == selected_item;
        panel.draw_row(l, i, selected);
        RECT r = panel.row_rect(l, i);
        r.left = l.content_left;
        r.right = l.content_right;
        panel.row_font->draw(menu_items->items[i], r, DT_LEFT | DT_VCENTER | DT_SINGLELINE,
                             selected ? p.row_focus_text : p.row_text);
    }
    static const std::vector<ui::s_hint> hints = {{"Enter", "Select"}, {"Esc", "Back"}};
    panel.draw_hints(l, hints);

    d3dContext->OMSetDepthStencilState(depth_state, oldref);
    ReleaseCOM(depth_state);
}

void c_menu::resize()
{
    panel.load_fonts();
}

int c_menu::update(double dt, int child_result, void *params)
{
    if (g_ih->get_result(BUTTON_DOWN, true) & c_input_handler::RESULT_DOWN ||
        g_ih->get_result(BUTTON_MENU_QAM, true) & c_input_handler::RESULT_DOWN)
    {
        selected_item = ++selected_item % menu_items->num_items;
    }
    else if (g_ih->get_result(BUTTON_UP, true) & c_input_handler::RESULT_DOWN)
    {
        selected_item--;
        if (selected_item < 0)
            selected_item = menu_items->num_items - 1;
    }
    else if (g_ih->get_result(BUTTON_OK, true) & c_input_handler::RESULT_DOWN)
    {
        *(int *)params = selected_item;
        dead = true;
        g_ih->ack();
        return c_task::TASK_RESULT_RETURN;
    }
    else if ((g_ih->get_result(BUTTON_CANCEL, true) & c_input_handler::RESULT_DOWN))
    {
        dead = true;
        g_ih->ack();
        return c_task::TASK_RESULT_CANCEL;
    }
    g_ih->ack();
    return c_task::TASK_RESULT_NONE;
}

void c_options_menu::init(void *params)
{
    auto p = (s_params *)params;
    title = p->title;
    parent = p->parent;
    items = p->items;
    get_note = p->get_note;
    panel.load_fonts();
}

void c_options_menu::resize()
{
    panel.load_fonts();
}

int c_options_menu::update(double dt, int child_result, void *params)
{
    auto &item = items[selected_item];
    int num_items = (int)items.size();
    int adjust_mask = c_input_handler::RESULT_DOWN | (item.repeat ? c_input_handler::RESULT_REPEAT : 0);

    if (g_ih->get_result(BUTTON_DOWN, true) & c_input_handler::RESULT_DOWN)
    {
        selected_item = (selected_item + 1) % num_items;
        confirm = false;
    }
    else if (g_ih->get_result(BUTTON_UP, true) & c_input_handler::RESULT_DOWN)
    {
        selected_item = (selected_item + num_items - 1) % num_items;
        confirm = false;
    }
    else if (g_ih->get_result(BUTTON_LEFT, true) & adjust_mask)
    {
        if (item.get_value)
            item.change(-1);
    }
    else if (g_ih->get_result(BUTTON_RIGHT, true) & adjust_mask)
    {
        if (item.get_value)
            item.change(1);
    }
    else if (g_ih->get_result(BUTTON_OK, true) & c_input_handler::RESULT_DOWN)
    {
        if (item.confirm_label.empty() || confirm)
        {
            item.change(0);
            confirm = false;
        }
        else
        {
            confirm = true;
        }
    }
    else if (g_ih->get_result(BUTTON_CANCEL, true) & c_input_handler::RESULT_DOWN)
    {
        dead = true;
        g_ih->ack();
        return c_task::TASK_RESULT_CANCEL;
    }
    g_ih->ack();
    return c_task::TASK_RESULT_NONE;
}

void c_options_menu::draw()
{
    const ui::s_palette &p = ui::palette();
    ID3D11DepthStencilState *depth_state;
    UINT oldref;
    d3dContext->OMGetDepthStencilState(&depth_state, &oldref);

    std::string note = get_note ? get_note() : "";
    auto l = panel.layout(options_menu_width, !title.empty(), !parent.empty(), (int)items.size(), !note.empty());
    panel.draw_panel(l, parent, title);
    const UINT format = DT_VCENTER | DT_SINGLELINE;
    for (int i = 0; i < (int)items.size(); i++)
    {
        auto &item = items[i];
        bool selected = i == selected_item;
        panel.draw_row(l, i, selected);
        RECT r = panel.row_rect(l, i);
        r.left = l.content_left;
        r.right = l.content_right;
        bool confirming = confirm && selected;
        panel.row_font->draw(confirming ? item.confirm_label.c_str() : item.label.c_str(), r, format | DT_LEFT,
                             selected ? p.row_focus_text : p.row_text);
        if (!item.get_value)
            continue;
        std::string value = item.get_value();
        int gap = ui::px(value_arrow_gap);
        int value_width = panel.value_font->measure(value.c_str());
        int value_left; //of what's drawn for the value, so a slider can go to its left
        if (!selected)
        {
            panel.value_font->draw(value.c_str(), r, format | DT_RIGHT, p.row_value);
            value_left = r.right - value_width;
        }
        else
        {
            //the selected setting can be changed with left and right, which the arrows either side show
            int arrow_width = panel.value_font->measure(">");
            RECT right_arrow = r;
            panel.value_font->draw(">", right_arrow, format | DT_RIGHT, p.row_arrow);
            RECT value_rect = r;
            value_rect.right -= arrow_width + gap;
            panel.value_font->draw(value.c_str(), value_rect, format | DT_RIGHT, p.row_focus_value);
            RECT left_arrow = value_rect;
            left_arrow.right -= value_width + gap;
            panel.value_font->draw("<", left_arrow, format | DT_RIGHT, p.row_arrow);
            value_left = left_arrow.right - arrow_width;
        }
        if (item.get_fraction)
        {
            //a track, filled as far as the value
            double fraction = std::clamp(item.get_fraction(), 0.0, 1.0);
            s_color color = selected ? p.row_focus_value : p.row_value;
            int right = value_left - gap;
            int left = right - ui::px(slider_width);
            int center = (r.top + r.bottom) / 2;
            int half = (std::max)(ui::px(slider_height) / 2, 1);
            ui::draw_rect(left, center - half, right, center + half, half, ui::faded(color, .3));
            ui::draw_rect(left, center - half, left + (right - left) * fraction, center + half, half, color);
        }
    }

    if (!note.empty())
    {
        RECT r = {l.content_left, l.note_top, l.content_right, l.note_top + ui::px(note_height)};
        panel.note_font->draw(note.c_str(), r, format | DT_LEFT, p.note);
    }

    bool is_setting = (bool)items[selected_item].get_value;
    static const std::vector<ui::s_hint> setting_hints = {{"Left/Right", "Change"}, {"Esc", "Back"}};
    static const std::vector<ui::s_hint> action_hints = {{"Enter", "Select"}, {"Esc", "Back"}};
    panel.draw_hints(l, is_setting ? setting_hints : action_hints);

    d3dContext->OMSetDepthStencilState(depth_state, oldref);
    ReleaseCOM(depth_state);
}
