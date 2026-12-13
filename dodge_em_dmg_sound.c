#include <gb/gb.h>
#include <stdint.h>

/*
 * Dodge 'Em DMG (with Sound) - Atari 2600 Tribute for Original Game Boy (DMG-01)
 * Compile with GBDK-2020:
 *   lcc -Wa-l -Wl-m -Wl-j -o dodge_em.gb dodge_em_dmg_sound.c
 */

const unsigned char tile_data[] = {
    // Tile 0: Blank (Lightest DMG shade)
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,

    // Tile 1: Track Wall (Solid dark block)
    0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
    0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,

    // Tile 2: Dot / Pickup (Centered small square)
    0x00,0x00,0x00,0x00,0x18,0x18,0x3C,0x3C,
    0x3C,0x3C,0x18,0x18,0x00,0x00,0x00,0x00,

    // Tile 3: Player Car Sprite (Sleek racer)
    0x3C,0x00,0x7E,0x3C,0xFF,0x66,0xDB,0xFF,
    0xDB,0xFF,0xFF,0x66,0x7E,0x3C,0x3C,0x00,

    // Tile 4: Enemy Crash Car Sprite (Inverted/striped rival)
    0x3C,0x3C,0x66,0x7E,0xFF,0xDB,0xBD,0xFF,
    0xBD,0xFF,0xFF,0xDB,0x66,0x7E,0x3C,0x3C
};

#define MAP_W 20
#define MAP_H 18

const uint8_t lane_min_x[4] = {1, 3, 5, 7};
const uint8_t lane_max_x[4] = {18, 16, 14, 12};
const uint8_t lane_min_y[4] = {1, 3, 5, 7};
const uint8_t lane_max_y[4] = {16, 14, 12, 10};

uint8_t map_grid[MAP_H][MAP_W];
uint16_t dots_remaining = 0;
uint8_t lives = 3;
uint8_t level = 1;

typedef struct {
    uint8_t lane;
    uint8_t x;
    uint8_t y;
    int8_t dir;
} Car;

Car player;
Car enemy;

// --- DMG Hardware Sound Functions ---

void init_sound(void) {
    NR52_REG = 0x80; // Master sound ON
    NR50_REG = 0x77; // Max volume for both Left and Right channels
    NR51_REG = 0xFF; // Route all 4 channels to both speakers
}

// Short crisp blip when picking up a dot (Channel 1)
void sfx_dot(void) {
    NR10_REG = 0x16; // Slight upward pitch sweep
    NR11_REG = 0x80; // 50% duty cycle
    NR12_REG = 0xA2; // Initial volume 10, quick decay
    NR13_REG = 0x00; // Frequency low byte
    NR14_REG = 0x86; // Trigger + high frequency
}

// Quick whoosh when switching lanes (Channel 1)
void sfx_lane(void) {
    NR10_REG = 0x25; // Upward sweep
    NR11_REG = 0x40; // 25% duty cycle
    NR12_REG = 0x82; // Medium volume, fast decay
    NR13_REG = 0x40;
    NR14_REG = 0x85;
}

// Explosion / crash noise on head-on collision (Channel 4 Noise)
void sfx_crash(void) {
    NR41_REG = 0x00; // Max sound length
    NR42_REG = 0xF3; // Max volume, medium-slow decay
    NR43_REG = 0x57; // Low rumble noise frequency
    NR44_REG = 0x80; // Trigger noise channel
}

// Rising 3-note jingle when clearing a stage (Channel 1)
void sfx_clear(void) {
    uint8_t notes_lo[3] = {0x00, 0x80, 0xC0};
    uint8_t notes_hi[3] = {0x85, 0x86, 0x87};
    uint8_t i;
    for (i = 0; i < 3; i++) {
        NR10_REG = 0x00;
        NR11_REG = 0x80;
        NR12_REG = 0xC3;
        NR13_REG = notes_lo[i];
        NR14_REG = notes_hi[i];
        delay(120);
    }
}

// --- Game Logic ---

void init_map(void) {
    uint8_t x, y, l;
    dots_remaining = 0;

    for (y = 0; y < MAP_H; y++) {
        for (x = 0; x < MAP_W; x++) {
            map_grid[y][x] = 1;
        }
    }

    for (l = 0; l < 4; l++) {
        uint8_t x0 = lane_min_x[l];
        uint8_t x1 = lane_max_x[l];
        uint8_t y0 = lane_min_y[l];
        uint8_t y1 = lane_max_y[l];

        for (x = x0; x <= x1; x++) {
            map_grid[y0][x] = 2;
            map_grid[y1][x] = 2;
            dots_remaining += 2;
        }
        for (y = y0 + 1; y < y1; y++) {
            map_grid[y][x0] = 2;
            map_grid[y][x1] = 2;
            dots_remaining += 2;
        }
    }

    for (y = 1; y <= 16; y++) {
        if (y != 8 && y != 9) {
            if (map_grid[y][9] == 1) map_grid[y][9] = 0;
            if (map_grid[y][10] == 1) map_grid[y][10] = 0;
        }
    }
    for (x = 1; x <= 18; x++) {
        if (x != 9 && x != 10) {
            if (map_grid[8][x] == 1) map_grid[8][x] = 0;
            if (map_grid[9][x] == 1) map_grid[9][x] = 0;
        }
    }

    for (y = 0; y < MAP_H; y++) {
        set_bkg_tiles(0, y, MAP_W, 1, map_grid[y]);
    }
}

void reset_positions(void) {
    player.lane = 0;
    player.x = 9;
    player.y = 16;
    player.dir = 1;

    enemy.lane = 0;
    enemy.x = 10;
    enemy.y = 1;
    enemy.dir = -1;
}

void step_car(Car *c) {
    uint8_t x0 = lane_min_x[c->lane];
    uint8_t x1 = lane_max_x[c->lane];
    uint8_t y0 = lane_min_y[c->lane];
    uint8_t y1 = lane_max_y[c->lane];

    if (c->dir == 1) {
        if (c->y == y0 && c->x < x1) c->x++;
        else if (c->x == x1 && c->y < y1) c->y++;
        else if (c->y == y1 && c->x > x0) c->x--;
        else if (c->x == x0 && c->y > y0) c->y--;
    } else {
        if (c->y == y0 && c->x > x0) c->x--;
        else if (c->x == x0 && c->y < y1) c->y++;
        else if (c->y == y1 && c->x < x1) c->x++;
        else if (c->x == x1 && c->y > y0) c->y--;
    }
}

uint8_t try_change_lane(Car *c, int8_t delta) {
    int8_t target = (int8_t)c->lane + delta;
    if (target < 0 || target > 3) return 0;

    if (c->x == 9 || c->x == 10) {
        if (c->y == lane_min_y[c->lane]) {
            c->lane = (uint8_t)target;
            c->y = lane_min_y[c->lane];
            return 1;
        } else if (c->y == lane_max_y[c->lane]) {
            c->lane = (uint8_t)target;
            c->y = lane_max_y[c->lane];
            return 1;
        }
    } else if (c->y == 8 || c->y == 9) {
        if (c->x == lane_min_x[c->lane]) {
            c->lane = (uint8_t)target;
            c->x = lane_min_x[c->lane];
            return 1;
        } else if (c->x == lane_max_x[c->lane]) {
            c->lane = (uint8_t)target;
            c->x = lane_max_x[c->lane];
            return 1;
        }
    }
    return 0;
}

void update_sprites(void) {
    move_sprite(0, (player.x * 8) + 8, (player.y * 8) + 16);
    move_sprite(1, (enemy.x * 8) + 8, (enemy.y * 8) + 16);
}

void main(void) {
    uint8_t frame_counter = 0;
    uint8_t move_delay = 8;
    uint8_t joy;
    uint8_t blank_tile = 0;

    init_sound();

    set_bkg_data(0, 5, tile_data);
    set_sprite_data(0, 5, tile_data);

    set_sprite_tile(0, 3);
    set_sprite_tile(1, 4);

    SHOW_BKG;
    SHOW_SPRITES;
    DISPLAY_ON;

    init_map();
    reset_positions();
    update_sprites();

    while (1) {
        wait_vbl_done();
        joy = joypad();

        uint8_t current_delay = (joy & J_A) ? (move_delay / 2) : move_delay;
        uint8_t switched = 0;

        if (joy & J_UP) {
            switched = try_change_lane(&player, (player.y <= 8) ? -1 : 1);
        } else if (joy & J_DOWN) {
            switched = try_change_lane(&player, (player.y >= 9) ? -1 : 1);
        } else if (joy & J_LEFT) {
            switched = try_change_lane(&player, (player.x <= 9) ? -1 : 1);
        } else if (joy & J_RIGHT) {
            switched = try_change_lane(&player, (player.x >= 10) ? -1 : 1);
        }

        if (switched) {
            sfx_lane();
            update_sprites();
        }

        frame_counter++;
        if (frame_counter >= current_delay) {
            frame_counter = 0;

            step_car(&player);

            if (enemy.lane < player.lane) try_change_lane(&enemy, 1);
            else if (enemy.lane > player.lane) try_change_lane(&enemy, -1);

            step_car(&enemy);

            if (map_grid[player.y][player.x] == 2) {
                map_grid[player.y][player.x] = 0;
                set_bkg_tiles(player.x, player.y, 1, 1, &blank_tile);
                dots_remaining--;
                sfx_dot();
            }

            update_sprites();

            if (player.x == enemy.x && player.y == enemy.y) {
                sfx_crash();
                delay(450);
                lives--;
                if (lives == 0) {
                    lives = 3;
                    level = 1;
                    move_delay = 8;
                    init_map();
                }
                reset_positions();
                update_sprites();
            }

            if (dots_remaining == 0) {
                sfx_clear();
                delay(300);
                level++;
                if (move_delay > 3) move_delay--;
                init_map();
                reset_positions();
                update_sprites();
            }
        }
    }
}
