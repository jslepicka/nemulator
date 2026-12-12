module;
#include "d3d11.h"

export module nemulator:qam;
import nemulator.std;

import task;
import font;
import vec;
import ui;

//the quick access menu: a panel that drops down from the top of the menu, with the systems that have games
//above a strip of the letters games start with.  Select (or Up from the top row of games) opens it on the
//letters, to jump to one; Up moves to the systems, to show another
export class c_qam :
    public c_task
{
public:
    c_qam();
    ~c_qam();
    void init(void *params);
    int update(double dt, int child_result, void *params);
    void draw();
    void resize();
    void load_fonts();
    void set_valid_chars(int *v);
    //puts the cursor on the letter for c
    void set_char(char c);
    //the first character of the selected game's title, whose letter is marked
    void set_current_char(char c);
    void set_systems(const std::vector<std::string> &system_names, int active);
    //set each frame: whether the tab at the top of the screen, which shows the menu can be pulled down, is
    //shown, and what it says (the system being shown)
    void set_tab(bool visible, const std::string &label);
    void activate();
    //after returning TASK_RESULT_RETURN, either a system was chosen or params holds the chosen character
    bool system_chosen() { return result == RESULT_SYSTEM; }
    int get_system() { return selected_system; }
private:
    static int char_index(char c);
    void draw_tab(double alpha);
    bool tab_visible = false;
    std::string tab_label;

    ui::c_user ui_user;
    c_font *tab_font;
    c_font *letter_font;
    c_font *hint_font;
    c_font *key_font;
    int selected; //the letter under the cursor
    static const char *c;
    double scroll_timer;
    static const double scroll_delay;
    double focus; //eases from 0 to 1 as the panel drops down, and back as it goes up
    int state;
    int result;
    enum STATE
    {
        STATE_ACTIVATED = 0,
        STATE_SCROLL_IN,
        STATE_SCROLL_OUT,
        STATE_READY,
        STATE_IDLE
    };
    enum RESULT
    {
        RESULT_CANCEL,
        RESULT_CHAR,
        RESULT_SYSTEM
    };
    enum ROW
    {
        ROW_SYSTEM,
        ROW_CHAR
    };
    int row;
    int *valid_chars;
    std::vector<std::string> systems; //as shown in the tabs, without the maker
    int selected_system; //the system under the cursor
    int active_system; //the system the menu is currently showing
    void layout_systems();
    void update_system_scroll_target();
    std::vector<int> system_lefts; //left edge of each tab, relative to the first
    std::vector<int> system_widths;
    int tabs_left; //client pixels the tabs can use
    int tabs_right;
    int tabs_width; //all of the tabs, with the gaps between them
    double system_scroll; //pixels the tabs are scrolled left when they don't all fit; eases toward the target
    double system_scroll_target;
    static const double system_scroll_time;
    //which row has focus: 0 for the letters, 1 for the systems.  eases toward the row with focus
    double row_blend;
    static const double row_blend_time;
    int current; //the letter of the selected game
};
