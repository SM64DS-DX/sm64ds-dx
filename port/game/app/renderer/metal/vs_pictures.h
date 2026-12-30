// The VS / co-op boards' and the VS and minigame screens' pictures (vs_pictures.mm, CoreGraphics into Metal textures;
// the drawing): picking VS on the title brings up, over the VS lobby, who is playing -- on their own, 2, 3 or 4
// on this machine (split screen, a controller each) or over the network (host, join). The game waits while it is up.
// The boards' state, choices and words are core's (core/ui/vs_board.h); this draws them.
#pragma once

#import <Metal/Metal.h>

#include "core/ui/vs_board.h"   // the boards' state and choices; their pictures here

id<MTLTexture> vs_choice_tag_texture(int pad, id<MTLDevice> dev);   // its tag (P1, or P1 OK! in its colour)
// a page's hint strip for the bar (kW x 80, the board's foot at its scale; clear behind): 1 the title menu, 3 the
// file select, 4 the star select, 5 the pause, 6 Quit's prompt, 7 the course-clear prompt, 8 a list prompt (game
// over, save) -- game_rt.cpp's HiresPresent::hints -- and VS: 10 how many, 11 the colours, 12 the course, 14 the end (Play Again / Quit VS)
id<MTLTexture> vs_hint_bar_texture(int kind, id<MTLDevice> dev);           // controllers connected: 2-4 players need that many
id<MTLTexture> vs_choice_texture(id<MTLDevice> dev);   // nil while closed; redrawn when it changed
// the VS course select on the hall: the course's name (0-3) in the game's font on a dark pill, and
// an arrow (yellow, outlined) to lay beside its painting
id<MTLTexture> vs_course_name_texture(int course, id<MTLDevice> dev);
id<MTLTexture> vs_course_title_texture(int course, id<MTLDevice> dev);   // ... in capitals, yellow to red, as the touch screen's course page has them
id<MTLTexture> vs_course_arrow_texture(bool right, id<MTLDevice> dev);
// the VS screens' hints along the foot (the connected controller's buttons), 16:9 the board's size: 0 the course
// select on the hall (Course, Select), 1 the split pause (Choose, Continue, Select); and a plain dimming
id<MTLTexture> vs_hints_texture(int which, id<MTLDevice> dev);
id<MTLTexture> vs_dim_texture(id<MTLDevice> dev);
// after a match, on one screen: PLAY AGAIN and QUIT VS buttons on the results hall, sel (0 / 1) picked (16:9, the board's size)
id<MTLTexture> vs_rematch_texture(int sel, id<MTLDevice> dev);
// split screen VS paused: the whole window's overlay (16:9), Continue / Quit VS with sel (0 / 1) picked, by player `by`
id<MTLTexture> vs_pause_texture(int sel, int by, id<MTLDevice> dev);   // (sel: 0 Continue, 1 How to Play, 2 Quit VS)
id<MTLTexture> vs_howto_texture(id<MTLDevice> dev);   // VS Battle: How to Play -- the rules and controls
// a minigame paused in Touchless mode or on one screen: the pad's controls (band: 0 touch, 1 slingshot, 2 curling, 3 snowball),
// mg_controls_width() x the board's height, put beside the DS's rules
id<MTLTexture> mg_controls_texture(int band, id<MTLDevice> dev);
int mg_controls_width();
// the minigame menus' D-pad cursor: the VS boards' white halo round a w x h (pixels) button, band wide, edged dark
id<MTLTexture> mg_dot_texture(int d, int ring, int edge, id<MTLDevice> dev);
id<MTLTexture> mg_rules_texture(id<MTLDevice> dev);   // Touchless: Start (Return) RULES, where the DS showed A RULES
id<MTLTexture> mg_press_texture(bool pressed, id<MTLDevice> dev);   // Touchless: the confirm button where the DS showed touch-the-screen
// (glow_only: the glow past the dark edge alone, the same size and place -- Display -> Menu halo glow's brighten)
id<MTLTexture> mg_cursor_texture(int w, int h, int band, int edge, int round, int turn, int glow, id<MTLDevice> dev, bool glow_only = false);
// (*glow_out, if given: its glow alone, the same size, made with it -- Display -> Menu halo glow's brighten;
//  smooth: the bits' steps rounded first -- a shape traced from the DS's own pixels, drawn round the pack's smooth art;
//  grow: and its edge moved out that many bits -- the pack's art a little bigger than the DS's sprite, its rim drawn past)
id<MTLTexture> mg_outline_texture(const uint8_t *bits, int w, int h, float s, float band, float edge, float glow, id<MTLDevice> dev,
                                  id<MTLTexture> *glow_out = nullptr, float smooth = 0, float grow = 0);
// Mario's Slides' rung to come: a see-through line x0, y0 to x1, y1 (pixels) in a w x h texture, red when refused
id<MTLTexture> mg_rung_texture(int w, int h, int x0, int y0, int x1, int y1, int thick, int edge, bool refused, id<MTLDevice> dev);
id<MTLTexture> vs_tip_texture(int kind, id<MTLDevice> dev);   // VS Battle: a first-time tip (1 weapon, 2 egg, 3 weapons dropped)
// a label on a dark pill in the game's lettering (co-op: "Out until the next course" ...), cached by its text
id<MTLTexture> vs_label_texture(const char *s, id<MTLDevice> dev);
// the VS time for a player's HUD (TIME over the seconds; red the last five)
id<MTLTexture> vs_time_texture(int secs, bool up, id<MTLDevice> dev);
// a player's results (stars, coins) to lay over their Yoshi on the results hall
id<MTLTexture> vs_score_texture(int stars, int coins, id<MTLDevice> dev);
// ... the matches they have won this session ("2 Wins")
id<MTLTexture> vs_wins_texture(int wins, id<MTLDevice> dev);
// VS Battle: a player's panel -- their Yoshi's head and lives, their POWER pie (0-8); out: "Out"
id<MTLTexture> map_arrow_texture(int heading, id<MTLDevice> dev);   // the map's direction arrow, turned to heading (0-2047 clockwise from up)
id<MTLTexture> vs_head_texture(int chr, int col, id<MTLDevice> dev);   // a character's outlined head (0 Mario .. 3 Yoshi, in colour col)
// (col: the player's Yoshi colour, VS's eight; chr: the head -- 0 Mario .. 3 a Yoshi; co-op's lives rows above and below)
id<MTLTexture> vs_battle_texture(int power, int lives, bool out, int col, id<MTLDevice> dev, int chr = 3);
id<MTLTexture> vs_weapon_texture(int kind, int shots, id<MTLDevice> dev);   // VS Battle: a weapon's icon and shots (1 the Bob-omb Cannon, 2 the Bullet Bill Launcher)
id<MTLTexture> vs_ammo_texture(int kind, id<MTLDevice> dev);
id<MTLTexture> vs_items_texture(int sel, int cannon, int launcher, int eggs, int col, id<MTLDevice> dev, int blue = 0, int held = 0);   // VS Battle: the item row (0 basic, 1 eggs, 2 cannon, 3 launcher selected)
id<MTLTexture> vs_item_pop_texture(int sel, int col, id<MTLDevice> dev);   // VS Battle: the item just selected, large, its name under it   // VS Battle: an ammo pickup's card (icon and +5)
id<MTLTexture> vs_super_texture(id<MTLDevice> dev);
id<MTLTexture> vs_gold_texture(const char *s, bool red, id<MTLDevice> dev);   // VS Battle: words or a count in the banners' gold (red: the last seconds)
id<MTLTexture> vs_clock_texture(int secs, id<MTLDevice> dev);   // VS Battle: the match clock, M:SS on a dark pill
id<MTLTexture> vs_battle_banner_texture(id<MTLDevice> dev);   // "BATTLE!" over VS Battle's countdown   // "SUPER STAR TIME!", gold, for the VS Super Star
// ... and their placing above it: rank 0-3 (1st..4th), or Last, or Draw (everyone level)
id<MTLTexture> vs_place_texture(int rank, bool last, bool draw, id<MTLDevice> dev);
