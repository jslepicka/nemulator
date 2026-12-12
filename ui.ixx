module;
#include <windows.h>

export module ui;
import nemulator.std;
import vec;
import font;

//what the menu screens share: the fonts and colors they use, and drawing rounded rectangles, panels and key
//hints in screen space.  Sizes are designed for a client area 720 pixels tall and scaled to the real one with
//px().
export namespace ui
{
//titles, and everything else.  both come with Windows 10 (Bahnschrift since version 1709) and 11.  GDI lists
//each of Bahnschrift's styles as a face of its own, so the style is chosen by name rather than by weight
constexpr const char *display_face = "Bahnschrift SemiBold SemiCondensed";
constexpr int display_weight = 0;
constexpr const char *text_face = "Segoe UI";
//icons, which also come with Windows 10 and 11
constexpr const char *icon_face = "Segoe MDL2 Assets";
constexpr const wchar_t *stopwatch_icon = L"\xE916";

//design pixels to client pixels
double scale();
int px(double design_pixels);
//a font sized in design pixels, measured like a css font size
c_font *make_font(const char *face, double design_pixels, int weight = 0);

//colors are written as srgb, like a web color, and converted to the linear rgb s_color holds
s_color srgb(unsigned int rgb, float alpha = 1.0f);
s_color faded(s_color color, double alpha);

//the menus' colors and shapes.  Panels are frosted glass: the games behind them, blurred, under a tint
struct s_palette
{
    s_color text; //titles, and text that's highlighted
    s_color text_muted; //secondary text: system names, hints, unselected tabs and letters
    s_color text_disabled; //letters no game starts with
    s_color accent; //the active system's underline, and the quick access menu's cursor
    s_color on_accent; //text on the accent color
    s_color key_cap; //behind the key in a key hint
    s_color panel;
    s_color panel_border;
    s_color row_focus; //the selected row of a menu
    s_color row_text;
    s_color row_value;
    s_color row_focus_text; //on the selected row
    s_color row_focus_value;
    s_color row_arrow; //either side of the selected setting's value
    s_color strip_focus; //the row of the quick access menu that has focus
    s_color note; //warnings below a menu
    s_color shadow;
    s_color ring; //the selected game's border, at its brightest
    //design pixels
    double panel_radius;
    double row_radius;
    double pill_radius; //the quick access menu's cursor, and the selected cell in input config
    s_color glass_tint;
    double glass_saturation;
};
const s_palette &palette();

//"Nintendo Game Boy" is "Game Boy" in the system tabs, where there isn't room for the maker
std::string short_system_name(const std::string &name);

//keeps the drawing resources for rectangles while anything that draws them exists, the way c_font keeps
//its pipeline.  They're created the first time something is drawn
class c_user
{
  public:
    c_user();
    ~c_user();
    c_user(const c_user &) = delete;
    c_user &operator=(const c_user &) = delete;
};

//a rectangle in client pixels with corners rounded by radius.  softness is how many pixels the edge fades
//over, e.g. for a shadow; the default just antialiases it.  a border width draws only the outline
void draw_rect(double left, double top, double right, double bottom, double radius, s_color color,
               double softness = 1.0, double border = 0.0);

//a triangle pointing down that fills the rectangle, in client pixels
void draw_down_arrow(double left, double top, double right, double bottom, s_color color);

//the panel menus sit in, in client pixels: a shadow, then the panel with its border.  alpha fades all of
//it; a negative radius uses the style's
void draw_panel(double left, double top, double right, double bottom, bool shadow = true, double alpha = 1.0,
                double radius = -1.0);

//a key shown in a cap, followed by what it does: Enter Play
struct s_hint
{
    std::string key;
    std::string action;
};
int measure_hints(c_font *key_font, c_font *action_font, const std::vector<s_hint> &hints);
//left and center_y are client pixels.  depth state is left disabled, as c_font leaves it
void draw_hints(c_font *key_font, c_font *action_font, const std::vector<s_hint> &hints, int left, int center_y,
                double alpha = 1.0);
} //namespace ui
