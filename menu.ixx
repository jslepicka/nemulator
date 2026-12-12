module;
#include "d3d11.h"

export module nemulator.menu;
import nemulator.std;
import task;
import font;
import vec;
import ui;

//menus are drawn as a panel in the middle of the screen, with a row for each item, the selected one
//highlighted, and key hints at the bottom
export class c_menu_panel
{
  public:
    c_menu_panel();
    ~c_menu_panel();
    void load_fonts();
    //the panel is width design pixels wide, and as tall as its contents: an optional header (parent is
    //shown small above the title), extra design pixels of room for the caller (e.g. column headings), the
    //rows, an optional note, and the hints
    struct s_layout
    {
        int left;
        int top;
        int right;
        int bottom;
        int extra_top; //of the caller's room, above the rows
        int rows_top; //of the first row
        int row_pitch; //from one row to the next
        int row_height;
        int content_left; //where text starts, and ends on the right
        int content_right;
        int note_top;
        int hints_center;
    };
    s_layout layout(double width, bool has_header, bool has_parent, int num_rows, bool has_note,
                    double row_height = default_row_height, double extra = 0.0);
    static constexpr double default_row_height = 52.0; //design pixels
    void draw_panel(const s_layout &l, const std::string &parent, const std::string &title);
    //the row's background, when it's selected
    void draw_row(const s_layout &l, int row, bool selected);
    RECT row_rect(const s_layout &l, int row);
    void draw_hints(const s_layout &l, const std::vector<ui::s_hint> &hints);

    c_font *row_font = nullptr;
    c_font *value_font = nullptr;
    c_font *icon_font = nullptr; //next to a value
    c_font *title_font = nullptr;
    c_font *parent_font = nullptr;
    c_font *note_font = nullptr;
    c_font *hint_font = nullptr;
    c_font *key_font = nullptr;

  private:
    ui::c_user ui_user;
};

export class c_menu :
    public c_task
{
public:
    c_menu();
    virtual ~c_menu();
    virtual void init(void *params);
    virtual int update(double dt, int child_result, void *params);
    virtual void draw();
    virtual void resize();
    struct s_menu_items
    {
        int num_items;
        char **items;
        int selected = 0; //the item selected when the menu opens
        const char *title = nullptr; //shown above the items, if set
        const char *parent = nullptr; //the menu this one was opened from, shown above the title
    };

protected:
    c_menu_panel panel;
    std::string title;
    std::string parent;
    int selected_item;
    s_menu_items *menu_items;
};

//a list of settings showing each one's value.  Changes are applied through each item's callback as
//they're made; the menu returns TASK_RESULT_CANCEL when it's closed.
export class c_options_menu :
    public c_task
{
public:
    struct s_item
    {
        std::string label;
        //the value to display; items without one are actions, e.g., reset to defaults
        std::function<std::string()> get_value;
        //called with -1 or 1 for Left/Right (settings only), or 0 for Enter
        std::function<void(int)> change;
        bool repeat = false; //Left/Right repeat while held
        //if set, a slider beside the value shows where it is in its range, from 0 to 1
        std::function<double()> get_fraction;
        std::string confirm_label; //if set, Enter must be pressed again while this label is shown
    };
    struct s_params
    {
        std::string title;
        std::vector<s_item> items;
        //a warning shown below the list, e.g. when a setting doesn't suit the hardware.  empty for none
        std::function<std::string()> get_note;
        std::string parent; //the menu this one was opened from, shown above the title
    };
    void init(void *params);
    int update(double dt, int child_result, void *params);
    void draw();
    void resize();

private:
    c_menu_panel panel;
    std::string title;
    std::string parent;
    std::vector<s_item> items;
    int selected_item = 0;
    bool confirm = false;
    std::function<std::string()> get_note;
};
