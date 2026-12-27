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
    { "Base Deck",             "BASE",   "Original woodland cards",      0xD4A359 },
    { "Exiles & Partisans",    "E & P",  "Tournament standard deck",     0x4EA8DE },
    { "Squires & Disciples",   "S & D",  "Homeland expansion deck",      0x62B87A },
};

/* Official 13 factions with exact Reach values from Reach Values table
   and art_idx 0..12 matching root_art.c. */
const root_faction_info_t root_factions[ROOT_FACTION_COUNT] = {
    { "Marquise de Cat",        "Marquise",   true,  10,  0, 0xD96B27 },
    { "Eyrie Dynasties",        "Eyrie",      true,   7,  1, 0x2E6BB0 },
    { "Woodland Alliance",      "Alliance",   false,  3,  2, 0x4F9B3B },
    { "Vagabond",               "Vagabond",   false,  5,  3, 0x7D8590 },
    { "The Lizard Cult",        "Lizards",    false,  2,  4, 0x99BA2E },
    { "Riverfolk Company",      "Riverfolk",  false,  5,  5, 0x36A8B8 },
    { "Underground Duchy",      "Duchy",      true,   8,  6, 0xC78A52 },
    { "Corvid Conspiracy",      "Corvids",    false,  3,  7, 0x7B4EA3 },
    { "Lord of the Hundreds",   "Hundreds",   true,   9,  8, 0xC93232 },
    { "Keepers in Iron",        "Keepers",    true,   8,  9, 0x8A9AA8 },
    { "Lilypad Diaspora",       "Lilypad",    true,   7, 10, 0x3AA675 },
    { "Twilight Council",       "Twilight",   false,  4, 11, 0xC2882A },
    { "Knaves of the Deepwood", "Knaves",     false,  4, 12, 0x5C7868 },
    { "Vagabond",               "Vagabond",   false,  2,  3, 0x9099A4 },
};

/* Official 9 Vagabond / Knaves Captain character cards */
const char *const root_vb_chars[ROOT_VB_CHAR_COUNT] = {
    "Thief",
    "Tinker",
    "Ranger",
    "Vagrant",
    "Arbiter",
    "Scoundrel",
    "Adventurer",
    "Ronin",
    "Harrier",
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

static void shuffle_ints(int *arr, int n)
{
    for (int i = n - 1; i > 0; i--) {
        int j = root_rand_range(i + 1);
        int tmp = arr[i];
        arr[i] = arr[j];
        arr[j] = tmp;
    }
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

bool root_faction_is_vagabond(int fidx)
{
    return fidx == ROOT_FACTION_VAGABOND || fidx == ROOT_FACTION_VAGABOND_2;
}

static const uint8_t root_vb_char_art[ROOT_VB_CHAR_COUNT] = {
    ROOT_ART_VB_THIEF,      /* 0: Thief */
    ROOT_ART_VB_TINKER,     /* 1: Tinker */
    ROOT_ART_VB_RANGER,     /* 2: Ranger */
    ROOT_ART_VB_VAGRANT,    /* 3: Vagrant */
    ROOT_ART_VB_ARBITER,    /* 4: Arbiter */
    ROOT_ART_VB_SCOUNDREL,  /* 5: Scoundrel */
    ROOT_ART_VB_THIEF,      /* 6: Adventurer (default Vagabond fallback) */
    ROOT_ART_VB_RONIN,      /* 7: Ronin */
    ROOT_ART_VB_HARRIER,    /* 8: Harrier */
};

int root_adset_vagabond_char(int fidx)
{
    if (fidx == ROOT_FACTION_VAGABOND)   return root_match.vagabond_char_idx;
    if (fidx == ROOT_FACTION_VAGABOND_2) return root_match.vagabond2_char_idx;
    return -1;
}

int root_faction_art_idx(int fidx)
{
    if (fidx < 0 || fidx >= ROOT_FACTION_COUNT) return 0;
    if (root_faction_is_vagabond(fidx)) {
        int ch = root_adset_vagabond_char(fidx);
        if (ch >= 0 && ch < ROOT_VB_CHAR_COUNT) {
            return (int)root_vb_char_art[ch];
        }
    }
    return (int)root_factions[fidx].art_idx;
}

int root_adset_pool_card_reach(int pool_idx)
{
    if (pool_idx < 0 || pool_idx >= root_match.pool_count) return 0;
    int fidx = root_match.pool_factions[pool_idx];
    if (fidx < 0 || fidx >= ROOT_FACTION_COUNT) return 0;
    if (!root_faction_is_vagabond(fidx)) {
        return root_factions[fidx].reach;
    }
    /* First Vagabond in a match is 5 Reach; second Vagabond is 2 Reach */
    if (root_match.vagabond_first_pool < 0) {
        return 5;
    }
    return (pool_idx == root_match.vagabond_first_pool) ? 5 : 2;
}

/* Fixed minimum Reach of 17 regardless of player count */
int root_min_reach(int player_count)
{
    (void)player_count;
    return ROOT_MIN_REACH_FIXED;
}

int root_adset_target_reach(void)
{
    return root_min_reach(root_match.player_count);
}

int root_adset_current_reach(void)
{
    int sum = 0;
    int vb_count = 0;
    for (int s = 0; s < root_match.player_count; s++) {
        int fidx = root_match.seat_factions[s];
        if (fidx < 0 || fidx >= ROOT_FACTION_COUNT) continue;
        if (root_faction_is_vagabond(fidx)) {
            vb_count++;
            sum += (vb_count == 1) ? 5 : 2;
        } else {
            sum += root_factions[fidx].reach;
        }
    }
    return sum;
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
    root_match.vagabond_char_idx   = -1;
    root_match.vagabond2_char_idx  = -1;
    root_match.vagabond_first_pool = -1;
    for (int i = 0; i < ROOT_KNAVES_CAPTAINS; i++) root_match.knaves_captains[i] = -1;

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

/* ---------- Official ADSET A.8.2 + Reach Logic ---------- */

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

    int perm[ROOT_MAX_PLAYERS];
    for (int i = 0; i < n; i++) perm[i] = i;
    shuffle_ints(perm, n);

    /* Randomly choose starting seat & preserve clockwise order around table */
    int start_offset = root_rand_range(n);
    for (int i = 0; i < n; i++) {
        int src = perm[(start_offset + i) % n];
        snprintf(root_match.seat_names[i], ROOT_NAME_LEN, "%s", root_match.roster_names[src]);
        root_match.seat_factions[i] = -1;
    }
}

/* Computes the minimum possible total Reach of any valid completed draft
   (player_count picks out of pool_count = player_count + 1) that includes
   at least one Militant faction (guaranteed by A.8.2 Rule II locking the
   last Insurgent until a Militant is drafted).
   Handles 2 Vagabonds accurately: 1st Vagabond in a subset = 5 Reach, 2nd = 2 Reach. */
static int pool_min_valid_reach(void)
{
    int pool_n = root_match.pool_count;
    int total_militants = 0;
    for (int i = 0; i < pool_n; i++) {
        if (root_factions[root_match.pool_factions[i]].is_militant) {
            total_militants++;
        }
    }
    if (total_militants <= 0) return 0;

    int min_reach = 9999;
    for (int skip = 0; skip < pool_n; skip++) {
        int skip_f = root_match.pool_factions[skip];
        /* Skipping this card is only valid if at least 1 Militant remains picked */
        int rem_mil = total_militants - (root_factions[skip_f].is_militant ? 1 : 0);
        if (rem_mil < 1) continue;

        int draft_reach = 0;
        int vb_seen = 0;
        for (int i = 0; i < pool_n; i++) {
            if (i == skip) continue;
            int fi = root_match.pool_factions[i];
            if (root_faction_is_vagabond(fi)) {
                vb_seen++;
                draft_reach += (vb_seen == 1) ? 5 : 2;
            } else {
                draft_reach += root_factions[fi].reach;
            }
        }
        if (draft_reach < min_reach) {
            min_reach = draft_reach;
        }
    }
    return (min_reach == 9999) ? 0 : min_reach;
}

root_lock_reason_t root_adset_lock_reason(int pool_idx)
{
    if (pool_idx < 0 || pool_idx >= root_match.pool_count) return ROOT_LOCK_LAST_INSURGENT;
    if (root_match.pool_picked_by[pool_idx] >= 0) return ROOT_LOCK_NONE;

    int fidx = root_match.pool_factions[pool_idx];
    if (fidx < 0 || fidx >= ROOT_FACTION_COUNT) return ROOT_LOCK_LAST_INSURGENT;

    /* Official A.8.2 Rule II: If the LAST faction setup card dealt out is an
       Insurgent, it is locked until at least one Militant faction is chosen. */
    if (pool_idx == root_match.pool_count - 1 &&
        !root_match.militant_drafted &&
        !root_factions[fidx].is_militant) {
        return ROOT_LOCK_LAST_INSURGENT;
    }

    return ROOT_LOCK_NONE;
}

bool root_adset_is_pool_locked(int pool_idx)
{
    return root_adset_lock_reason(pool_idx) != ROOT_LOCK_NONE;
}

bool root_adset_can_pick(int pool_idx)
{
    if (pool_idx < 0 || pool_idx >= root_match.pool_count) return false;
    if (root_match.pool_picked_by[pool_idx] >= 0) return false;
    return root_adset_lock_reason(pool_idx) == ROOT_LOCK_NONE;
}

/* Deal distinct Vagabond character(s) (Rule III — 2 Vagabonds cannot share the
   same character) or Knaves 4 Captains (Rule IV). */
static void deal_special_character_cards(void)
{
    root_match.vagabond_char_idx  = -1;
    root_match.vagabond2_char_idx = -1;
    for (int i = 0; i < ROOT_KNAVES_CAPTAINS; i++) root_match.knaves_captains[i] = -1;

    bool has_vb1    = false;
    bool has_vb2    = false;
    bool has_knaves = false;
    for (int i = 0; i < root_match.pool_count; i++) {
        if (root_match.pool_factions[i] == ROOT_FACTION_VAGABOND)   has_vb1    = true;
        if (root_match.pool_factions[i] == ROOT_FACTION_VAGABOND_2) has_vb2    = true;
        if (root_match.pool_factions[i] == ROOT_FACTION_KNAVES)     has_knaves = true;
    }

    int deck[ROOT_VB_CHAR_COUNT];
    for (int i = 0; i < ROOT_VB_CHAR_COUNT; i++) deck[i] = i;
    shuffle_ints(deck, ROOT_VB_CHAR_COUNT);

    int pos = 0;
    if (has_vb1 && pos < ROOT_VB_CHAR_COUNT) {
        root_match.vagabond_char_idx = deck[pos++];
    }
    if (has_vb2 && pos < ROOT_VB_CHAR_COUNT) {
        root_match.vagabond2_char_idx = deck[pos++];
    }
    if (has_knaves) {
        for (int c = 0; c < ROOT_KNAVES_CAPTAINS && pos < ROOT_VB_CHAR_COUNT; c++) {
            root_match.knaves_captains[c] = deck[pos++];
        }
    }
}

void root_adset_deal_factions(void)
{
    int n = root_match.player_count;
    if (n < ROOT_MIN_PLAYERS) n = ROOT_MIN_PLAYERS;
    if (n > ROOT_MAX_PLAYERS) n = ROOT_MAX_PLAYERS;

    int pool_n = n + 1;
    if (pool_n > ROOT_MAX_POOL) pool_n = ROOT_MAX_POOL;

    int militants[ROOT_FACTION_COUNT];
    int m_count = 0;
    for (int i = 0; i < ROOT_FACTION_COUNT; i++) {
        if (root_factions[i].is_militant) militants[m_count++] = i;
    }

    /* Silently regenerate per A.8.2 until:
       1) Knaves of the Deepwood and Vagabond are NOT both in the same draft
       2) Minimum possible valid draft Reach (assuming >= 1 Militant pick,
          with 1st Vagabond = 5 Reach and 2nd Vagabond = 2 Reach) >= 17.
       Only the final valid pool is ever shown to players. */
    for (int attempt = 0; attempt < 500; attempt++) {
        root_match.pool_count          = pool_n;
        root_match.militant_drafted    = false;
        root_match.draft_pick_step     = 0;
        root_match.vagabond_first_pool = -1;
        for (int i = 0; i < ROOT_MAX_POOL; i++)    root_match.pool_picked_by[i] = -1;
        for (int i = 0; i < ROOT_MAX_PLAYERS; i++) root_match.seat_factions[i]  = -1;

        if (n == 2) {
            /* A.8.2 Rule I: Two Players — remove all Insurgent cards before dealing */
            int m_deck[ROOT_FACTION_COUNT];
            memcpy(m_deck, militants, (size_t)m_count * sizeof(int));
            shuffle_ints(m_deck, m_count);
            for (int i = 0; i < pool_n; i++) {
                root_match.pool_factions[i] = m_deck[i];
            }
        } else {
            /* A.8.2 Step 2:
               1) Shuffle Militant cards and deal 1 Militant into slot 0.
               2) Shuffle remaining Militants + all Insurgents (including 2nd Vagabond)
                  and deal `n` more cards in exact dealt order. */
            int first_m = militants[root_rand_range(m_count)];
            int rest[ROOT_FACTION_COUNT];
            int r_count = 0;
            for (int i = 0; i < ROOT_FACTION_COUNT; i++) {
                if (i != first_m) rest[r_count++] = i;
            }
            shuffle_ints(rest, r_count);

            root_match.pool_factions[0] = first_m;
            for (int i = 1; i < pool_n; i++) {
                root_match.pool_factions[i] = rest[i - 1];
            }
        }

        /* Rule: Knaves and Vagabond cannot both be in the same draft */
        bool has_knaves = false;
        int  vb_slots[2] = { -1, -1 };
        int  vb_found = 0;
        for (int i = 0; i < pool_n; i++) {
            int fi = root_match.pool_factions[i];
            if (fi == ROOT_FACTION_KNAVES) {
                has_knaves = true;
            } else if (root_faction_is_vagabond(fi)) {
                if (vb_found < 2) vb_slots[vb_found++] = i;
            }
        }
        if (has_knaves && vb_found > 0) {
            continue;
        }

        /* Normalize Vagabond slot IDs: lone Vagabond is always ROOT_FACTION_VAGABOND (5);
           if 2 Vagabonds are present, first slot is VAGABOND and second is VAGABOND_2. */
        if (vb_found == 1) {
            root_match.pool_factions[vb_slots[0]] = ROOT_FACTION_VAGABOND;
        } else if (vb_found == 2) {
            root_match.pool_factions[vb_slots[0]] = ROOT_FACTION_VAGABOND;
            root_match.pool_factions[vb_slots[1]] = ROOT_FACTION_VAGABOND_2;
        }

        if (pool_min_valid_reach() >= ROOT_MIN_REACH_FIXED) {
            break;
        }
    }

    /* Deal distinct Vagabond character card(s) (Rule III) or Knaves 4 Captains (Rule IV) */
    deal_special_character_cards();

    /* Start cursor on the first selectable card */
    root_match.draft_cursor = 0;
    for (int i = 0; i < root_match.pool_count; i++) {
        if (root_adset_can_pick(i)) {
            root_match.draft_cursor = i;
            break;
        }
    }
}

int root_adset_current_picker_seat(void)
{
    if (root_match.draft_pick_step >= root_match.player_count) return -1;
    /* Reverse turn order: last player in turn order picks first */
    return root_match.player_count - 1 - root_match.draft_pick_step;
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
    if (root_faction_is_vagabond(fidx) && root_match.vagabond_first_pool < 0) {
        root_match.vagabond_first_pool = pool_idx;
    }
    root_match.draft_pick_step++;

    if (!root_adset_draft_complete()) {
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

bool root_match_is_turn_overtime(void)
{
    return root_match.active && (root_match.turn_elapsed_sec > ROOT_TURN_OVERTIME_SEC);
}

void root_match_end(void)
{
    root_match.active = false;
    root_match.paused = false;
}
