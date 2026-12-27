#include "root_game.h"
#include "../../core/storage.h"
#include "../../../knobby_scryfall.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#ifdef SIMULATOR
#include "esp_random.h"
#else
#include <esp_random.h>
#endif

/* ---------- Static Root Data Tables ---------- */

const root_map_info_t root_maps[ROOT_MAP_COUNT] = {
    { "Autumn",   "AUTUMN",   "Classic woodland clearings",   0xD97724, 0x3A210D },
    { "Winter",   "WINTER",   "Snowbound frozen clearings",   0x5CA8E6, 0x10273D },
    { "Lake",     "LAKE",     "Ferry crossing & shoreline",   0x2AB0A5, 0x0C2D2E },
    { "Mountain", "MOUNTAIN", "Closed paths & highland pass", 0x9F7AEA, 0x24193A },
    { "Marsh",    "MARSH",    "Flooded clearings & bogs",     0x65A33A, 0x1A2D12 },
    { "Gorge",    "GORGE",    "Split ravine & bridges",       0xC85A3B, 0x351710 },
};

const root_deck_info_t root_decks[ROOT_DECK_COUNT] = {
    { "Base Deck",             "BASE",   "Original woodland cards",   0xD4A359 },
    { "Exiles & Partisans",    "E & P",  "Tactical faction powers",   0x4EA8DE },
    { "Squires & Disciples",   "S & D",  "Homeland expansion deck",   0x62B87A },
};

/* Exact 13 factions matching photo-1.jpg and root_art.c indices (0..12) */
const root_faction_info_t root_factions[ROOT_FACTION_COUNT] = {
    { "Marquise de Cat",        "Marquise",   true,   0, 0xD96B27 },
    { "Eyrie Dynasties",        "Eyrie",      true,   1, 0x2E6BB0 },
    { "Woodland Alliance",      "Alliance",   false,  2, 0x4F9B3B },
    { "Vagabond",               "Vagabond",   false,  3, 0x7D8590 },
    { "The Lizard Cult",        "Lizards",    false,  4, 0x99BA2E },
    { "Riverfolk Company",      "Riverfolk",  false,  5, 0x36A8B8 },
    { "Underground Duchy",      "Duchy",      true,   6, 0xC78A52 },
    { "Corvid Conspiracy",      "Corvids",    false,  7, 0x7B4EA3 },
    { "Lord of the Hundreds",   "Hundreds",   true,   8, 0xC93232 },
    { "Keepers in Iron",        "Keepers",    true,   9, 0x8A9AA8 },
    { "Lilypad Diaspora",       "Lilypad",    true,  10, 0x3AA675 },
    { "Twilight Council",       "Twilight",   false, 11, 0xC2882A },
    { "Knaves of the Deepwood", "Knaves",     false, 12, 0x5C7868 },
};

root_db_t    root_db;
root_match_t root_match;

/* ---------- Helpers ---------- */

static uint32_t root_rand_u32(void)
{
    return esp_random();
}

static int root_rand_range(int max_exclusive)
{
    if (max_exclusive <= 1) return 0;
    return (int)(root_rand_u32() % (uint32_t)max_exclusive);
}

static bool str_eq_ci(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static void trim_copy(char *dst, size_t dst_sz, const char *src)
{
    if (!dst || dst_sz == 0) return;
    dst[0] = '\0';
    if (!src) return;
    while (*src && isspace((unsigned char)*src)) src++;
    size_t len = strlen(src);
    while (len > 0 && isspace((unsigned char)src[len - 1])) len--;
    if (len >= dst_sz) len = dst_sz - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

const char *root_ordinal(int pos_1based)
{
    switch (pos_1based) {
    case 1:  return "1st";
    case 2:  return "2nd";
    case 3:  return "3rd";
    case 4:  return "4th";
    case 5:  return "5th";
    case 6:  return "6th";
    default: return "-";
    }
}

/* ---------- Persistence & Saved Players ---------- */

void root_db_save(void)
{
    root_db.magic   = ROOT_DB_MAGIC;
    root_db.version = ROOT_DB_VERSION;
    knobby_spiffs_save_file(ROOT_DB_PATH, &root_db, sizeof(root_db));
}

void root_db_init(void)
{
    memset(&root_db, 0, sizeof(root_db));
    memset(&root_match, 0, sizeof(root_match));
    for (int i = 0; i < ROOT_MAX_PLAYERS; i++) root_match.seat_factions[i] = -1;
    for (int i = 0; i < ROOT_MAX_POOL; i++)    root_match.pool_picked_by[i] = -1;

    if (knobby_spiffs_load_file(ROOT_DB_PATH, &root_db, sizeof(root_db)) &&
        root_db.magic == ROOT_DB_MAGIC &&
        root_db.version == ROOT_DB_VERSION) {
        if (root_db.saved_count > ROOT_MAX_SAVED_PLAYERS) root_db.saved_count = ROOT_MAX_SAVED_PLAYERS;
        if (root_db.history_count > ROOT_MAX_HISTORY)     root_db.history_count = ROOT_MAX_HISTORY;
        return;
    }

    memset(&root_db, 0, sizeof(root_db));
    root_db.magic   = ROOT_DB_MAGIC;
    root_db.version = ROOT_DB_VERSION;

    /* Seed from shared core NVS recent name list if any custom names exist */
    char shared_names[NAME_LIST_COUNT][NAME_LIST_LEN];
    memset(shared_names, 0, sizeof(shared_names));
    nvs_get_name_list(shared_names);
    for (int i = 0; i < NAME_LIST_COUNT; i++) {
        if (shared_names[i][0] != '\0' && strncmp(shared_names[i], "Player ", 7) != 0) {
            root_db_add_player(shared_names[i]);
        }
    }

#ifdef SIMULATOR
    /* Provide quick sample players in the simulator so ADSET can be tested immediately */
    if (root_db.saved_count == 0) {
        root_db_add_player("Alex");
        root_db_add_player("Sara");
        root_db_add_player("Omar");
        root_db_add_player("Maya");
    }
#endif
}

int root_db_find_player(const char *name)
{
    char clean[ROOT_NAME_LEN];
    trim_copy(clean, sizeof(clean), name);
    if (clean[0] == '\0') return -1;
    for (int i = 0; i < root_db.saved_count; i++) {
        if (str_eq_ci(root_db.players[i].name, clean)) {
            return i;
        }
    }
    return -1;
}

int root_db_add_player(const char *name)
{
    char clean[ROOT_NAME_LEN];
    trim_copy(clean, sizeof(clean), name);
    if (clean[0] == '\0') return -1;

    int existing = root_db_find_player(clean);
    if (existing >= 0) return existing;

    if (root_db.saved_count >= ROOT_MAX_SAVED_PLAYERS) return -1;
    int idx = root_db.saved_count++;
    memset(&root_db.players[idx], 0, sizeof(root_db.players[idx]));
    snprintf(root_db.players[idx].name, ROOT_NAME_LEN, "%s", clean);
    root_db_save();
    return idx;
}

bool root_db_remove_player(int idx)
{
    if (idx < 0 || idx >= root_db.saved_count) return false;
    /* Also remove from active pre-ADSET roster if present */
    int rpos = root_roster_find(root_db.players[idx].name);
    if (rpos >= 0) {
        for (int j = rpos; j < root_match.roster_count - 1; j++) {
            memcpy(root_match.roster_names[j], root_match.roster_names[j + 1], ROOT_NAME_LEN);
        }
        root_match.roster_count--;
    }
    for (int i = idx; i < root_db.saved_count - 1; i++) {
        root_db.players[i] = root_db.players[i + 1];
    }
    root_db.saved_count--;
    root_db_save();
    return true;
}

void root_db_record_match(int winner_seat)
{
    if (root_match.winner_recorded) return;
    if (root_match.player_count < ROOT_MIN_PLAYERS || root_match.player_count > ROOT_MAX_PLAYERS) return;
    if (winner_seat < 0 || winner_seat >= root_match.player_count) return;

    root_match.winner_recorded = true;
    root_db.total_matches++;

    /* Update per-player games/wins and per-turn-order games/wins */
    for (int s = 0; s < root_match.player_count; s++) {
        int pid = root_db_add_player(root_match.seat_names[s]);
        if (pid >= 0) {
            root_db.players[pid].games++;
            if (s == winner_seat) {
                root_db.players[pid].wins++;
            }
        }
        root_db.turn_order_games[s]++;
        if (s == winner_seat) {
            root_db.turn_order_wins[s]++;
        }
    }

    /* Prepend newest match to history (index 0 = most recent) */
    int keep = root_db.history_count;
    if (keep >= ROOT_MAX_HISTORY) keep = ROOT_MAX_HISTORY - 1;
    for (int i = keep; i > 0; i--) {
        root_db.history[i] = root_db.history[i - 1];
    }
    if (root_db.history_count < ROOT_MAX_HISTORY) {
        root_db.history_count++;
    }

    root_match_record_t *rec = &root_db.history[0];
    memset(rec, 0, sizeof(*rec));
    rec->map_idx        = (uint8_t)root_match.map_idx;
    rec->deck_idx       = (uint8_t)root_match.deck_idx;
    rec->player_count   = (uint8_t)root_match.player_count;
    rec->winner_seat    = (uint8_t)winner_seat;
    rec->winner_faction = (uint8_t)((root_match.seat_factions[winner_seat] >= 0)
                                    ? root_match.seat_factions[winner_seat] : 0);
    rec->rounds         = (uint16_t)root_match.round_number;
    rec->duration_sec   = root_match.match_elapsed_sec;
    for (int s = 0; s < root_match.player_count; s++) {
        snprintf(rec->names[s], ROOT_NAME_LEN, "%s", root_match.seat_names[s]);
        rec->factions[s] = (uint8_t)((root_match.seat_factions[s] >= 0) ? root_match.seat_factions[s] : 0);
    }

    root_db_save();
}

/* ---------- Pre-ADSET Match Roster ---------- */

void root_roster_clear(void)
{
    root_match.roster_count = 0;
    memset(root_match.roster_names, 0, sizeof(root_match.roster_names));
}

int root_roster_find(const char *name)
{
    char clean[ROOT_NAME_LEN];
    trim_copy(clean, sizeof(clean), name);
    if (clean[0] == '\0') return -1;
    for (int i = 0; i < root_match.roster_count; i++) {
        if (str_eq_ci(root_match.roster_names[i], clean)) {
            return i;
        }
    }
    return -1;
}

bool root_roster_add(const char *name)
{
    char clean[ROOT_NAME_LEN];
    trim_copy(clean, sizeof(clean), name);
    if (clean[0] == '\0') return false;
    if (root_roster_find(clean) >= 0) return true;
    if (root_match.roster_count >= ROOT_MAX_PLAYERS) return false;
    snprintf(root_match.roster_names[root_match.roster_count++], ROOT_NAME_LEN, "%s", clean);
    return true;
}

bool root_roster_toggle(const char *name)
{
    int pos = root_roster_find(name);
    if (pos >= 0) {
        for (int i = pos; i < root_match.roster_count - 1; i++) {
            memcpy(root_match.roster_names[i], root_match.roster_names[i + 1], ROOT_NAME_LEN);
        }
        root_match.roster_count--;
        return false;
    }
    return root_roster_add(name);
}

/* ---------- ADSET Steps A, B, C, D ---------- */

void root_adset_begin(void)
{
    root_match.active          = false;
    root_match.paused          = false;
    root_match.winner_recorded = false;
    root_match.player_count    = root_match.roster_count;
    if (root_match.player_count < ROOT_MIN_PLAYERS) root_match.player_count = ROOT_MIN_PLAYERS;
    if (root_match.player_count > ROOT_MAX_PLAYERS) root_match.player_count = ROOT_MAX_PLAYERS;

    for (int i = 0; i < root_match.player_count; i++) {
        snprintf(root_match.seat_names[i], ROOT_NAME_LEN, "%s", root_match.roster_names[i]);
        root_match.seat_factions[i] = -1;
    }

    root_adset_roll_map();
    root_adset_roll_deck();
    root_adset_roll_seats();
    root_adset_deal_factions();
}

void root_adset_roll_map(void)
{
    root_match.map_idx = root_rand_range(ROOT_MAP_COUNT);
}

void root_adset_step_map(int delta)
{
    if (delta == 0) return;
    int m = (root_match.map_idx + delta) % ROOT_MAP_COUNT;
    if (m < 0) m += ROOT_MAP_COUNT;
    root_match.map_idx = m;
}

void root_adset_roll_deck(void)
{
    root_match.deck_idx = root_rand_range(ROOT_DECK_COUNT);
}

void root_adset_step_deck(int delta)
{
    if (delta == 0) return;
    int d = (root_match.deck_idx + delta) % ROOT_DECK_COUNT;
    if (d < 0) d += ROOT_DECK_COUNT;
    root_match.deck_idx = d;
}

void root_adset_roll_seats(void)
{
    int n = root_match.player_count;
    if (n < ROOT_MIN_PLAYERS) return;

    /* Copy roster then Fisher-Yates shuffle into random clockwise seat order */
    int perm[ROOT_MAX_PLAYERS];
    for (int i = 0; i < n; i++) perm[i] = i;
    for (int i = n - 1; i > 0; i--) {
        int j = root_rand_range(i + 1);
        int tmp = perm[i];
        perm[i] = perm[j];
        perm[j] = tmp;
    }

    /* Randomly pick which clockwise seat starts first, then rotate so seat[0] is 1st */
    int start_offset = root_rand_range(n);
    for (int i = 0; i < n; i++) {
        int src = perm[(start_offset + i) % n];
        snprintf(root_match.seat_names[i], ROOT_NAME_LEN, "%s", root_match.roster_names[src]);
        root_match.seat_factions[i] = -1;
    }
}

void root_adset_deal_factions(void)
{
    int n = root_match.player_count;
    if (n < ROOT_MIN_PLAYERS) n = ROOT_MIN_PLAYERS;
    if (n > ROOT_MAX_PLAYERS) n = ROOT_MAX_PLAYERS;

    int pool_n = n + 1;
    if (pool_n > ROOT_MAX_POOL) pool_n = ROOT_MAX_POOL;

    /* 1. Guarantee at least one Militant faction */
    int militants[ROOT_FACTION_COUNT];
    int m_count = 0;
    for (int i = 0; i < ROOT_FACTION_COUNT; i++) {
        if (root_factions[i].is_militant) {
            militants[m_count++] = i;
        }
    }
    int guaranteed_m = militants[root_rand_range(m_count)];

    /* 2. Build remaining deck (12 factions) and Fisher-Yates shuffle */
    int rest[ROOT_FACTION_COUNT];
    int r_count = 0;
    for (int i = 0; i < ROOT_FACTION_COUNT; i++) {
        if (i != guaranteed_m) {
            rest[r_count++] = i;
        }
    }
    for (int i = r_count - 1; i > 0; i--) {
        int j = root_rand_range(i + 1);
        int tmp = rest[i];
        rest[i] = rest[j];
        rest[j] = tmp;
    }

    /* 3. Assemble players + 1 factions and shuffle display order */
    root_match.pool_count = pool_n;
    root_match.pool_factions[0] = guaranteed_m;
    for (int i = 1; i < pool_n; i++) {
        root_match.pool_factions[i] = rest[i - 1];
    }
    for (int i = pool_n - 1; i > 0; i--) {
        int j = root_rand_range(i + 1);
        int tmp = root_match.pool_factions[i];
        root_match.pool_factions[i] = root_match.pool_factions[j];
        root_match.pool_factions[j] = tmp;
    }

    for (int i = 0; i < ROOT_MAX_POOL; i++) {
        root_match.pool_picked_by[i] = -1;
    }
    for (int i = 0; i < ROOT_MAX_PLAYERS; i++) {
        root_match.seat_factions[i] = -1;
    }
    root_match.militant_drafted = false;
    root_match.draft_pick_step  = 0;

    /* Focus the first selectable (Militant) faction */
    root_match.draft_cursor = 0;
    for (int i = 0; i < pool_n; i++) {
        if (root_adset_can_pick(i)) {
            root_match.draft_cursor = i;
            break;
        }
    }
}

int root_adset_current_picker_seat(void)
{
    if (root_match.draft_pick_step >= root_match.player_count) return -1;
    /* Reverse starting order: last player in turn order picks first */
    return root_match.player_count - 1 - root_match.draft_pick_step;
}

bool root_adset_is_pool_locked(int pool_idx)
{
    if (pool_idx < 0 || pool_idx >= root_match.pool_count) return true;
    int fidx = root_match.pool_factions[pool_idx];
    if (fidx < 0 || fidx >= ROOT_FACTION_COUNT) return true;
    /* Lock Insurgent factions until at least one Militant faction has been drafted */
    if (!root_match.militant_drafted && !root_factions[fidx].is_militant) {
        return true;
    }
    return false;
}

bool root_adset_can_pick(int pool_idx)
{
    if (pool_idx < 0 || pool_idx >= root_match.pool_count) return false;
    if (root_match.pool_picked_by[pool_idx] >= 0) return false;
    if (root_adset_is_pool_locked(pool_idx)) return false;
    return true;
}

bool root_adset_draft_complete(void)
{
    return root_match.draft_pick_step >= root_match.player_count;
}

bool root_adset_pick_faction(int pool_idx)
{
    int picker = root_adset_current_picker_seat();
    if (picker < 0) return true;
    if (!root_adset_can_pick(pool_idx)) return false;

    int fidx = root_match.pool_factions[pool_idx];
    root_match.pool_picked_by[pool_idx] = picker;
    root_match.seat_factions[picker]    = fidx;
    if (root_factions[fidx].is_militant) {
        root_match.militant_drafted = true;
    }
    root_match.draft_pick_step++;

    if (!root_adset_draft_complete()) {
        /* Advance cursor to the next available selectable faction */
        for (int off = 1; off <= root_match.pool_count; off++) {
            int cand = (pool_idx + off) % root_match.pool_count;
            if (root_adset_can_pick(cand)) {
                root_match.draft_cursor = cand;
                break;
            }
        }
        return false;
    }
    return true;
}

void root_adset_step_cursor(int delta)
{
    if (root_match.pool_count <= 1 || delta == 0) return;
    int step = (delta > 0) ? 1 : -1;
    int next = (root_match.draft_cursor + step) % root_match.pool_count;
    if (next < 0) next += root_match.pool_count;
    root_match.draft_cursor = next;
}

/* ---------- Active Gameplay ---------- */

void root_match_start(void)
{
    root_match.active            = true;
    root_match.paused            = false;
    root_match.winner_recorded   = false;
    root_match.active_seat       = 0; /* 1st player starts */
    root_match.round_number      = 1;
    root_match.total_turns       = 1;
    root_match.match_elapsed_sec = 0;
    root_match.turn_elapsed_sec  = 0;
}

void root_match_pass_turn(void)
{
    if (!root_match.active || root_match.player_count <= 0) return;
    root_match.active_seat++;
    if (root_match.active_seat >= root_match.player_count) {
        root_match.active_seat = 0;
        root_match.round_number++;
    }
    root_match.total_turns++;
    root_match.turn_elapsed_sec = 0;
}

void root_match_tick_sec(void)
{
    if (!root_match.active || root_match.paused) return;
    root_match.match_elapsed_sec++;
    root_match.turn_elapsed_sec++;
}

void root_match_end(void)
{
    root_match.active = false;
    root_match.paused = false;
}
