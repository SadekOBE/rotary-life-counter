/**
 * Rotary Life Counter (Knobby) - Two-Way Google Sheets Sync
 *
 * Setup / Update:
 * 1. Open your Google Sheet -> Extensions -> Apps Script.
 * 2. Replace the entire script with this file and click Save.
 * 3. Click Deploy -> Manage deployments -> Edit (pencil icon) ->
 *    Version: "New version" -> Deploy.
 *    (First-time setup: Deploy -> New deployment -> Web app ->
 *     Execute as: Me, Who has access: Anyone, then copy the /exec URL
 *     into knobby/sheets_config.h as KNOBBY_SHEETS_URL.)
 * 4. Back in the Google Sheet, refresh the page and click:
 *    Knobby Sync -> Initialize Tabs & Rebuild Overall Stats
 *    to immediately deduplicate old matches and rebuild the Overall tab.
 *
 * Adding old matches manually from your phone:
 * - Just type rows into the "Matches" tab!
 * - Leave MatchID blank (the script auto-generates it on sync).
 * - DurationSec accepts either "45:00" (mm:ss), "1:15:00", or seconds like 2700.
 * - Fill Winner, WinnerCommander (optional if in P1-P6), and P1..P6 / Commanders.
 * - Next time you tap "Sync Sheet" on any device, all manual matches & updated
 *   Overall win rates (including Turn Order) sync right onto the device!
 */

var MATCHES_SHEET = "Matches";
var OVERALL_SHEET = "Overall";
var DECKS_SHEET = "Decks";
var MAX_RETURN_MATCHES = 40;

var MATCH_HEADERS = [
  "MatchID", "Date", "Turns", "DurationSec", "Winner", "WinnerCommander",
  "P1", "P1Commander", "P2", "P2Commander", "P3", "P3Commander",
  "P4", "P4Commander", "P5", "P5Commander", "P6", "P6Commander",
  "WinnerTurnOrder", "Place2TurnOrder", "Place3TurnOrder", "Place4TurnOrder"
];

function onOpen() {
  SpreadsheetApp.getUi()
    .createMenu("Knobby Sync")
    .addItem("Initialize Tabs & Rebuild Overall Stats", "rebuildAllMenu")
    .addToUi();
}

function rebuildAllMenu() {
  var ss = SpreadsheetApp.getActiveSpreadsheet();
  var sh = ensureMatchesSheet_(ss);
  var clean = cleanMatchesSheet_(sh);
  var matches = readAllMatches_(sh);
  ensureDecksSheet_(ss, matches);
  rebuildOverallSheet_(ss, matches);
  var msg = "Overall stats rebuilt from " + matches.length + " matches.";
  if (clean.duplicates > 0) {
    msg += " Removed " + clean.duplicates + " duplicate match row" + (clean.duplicates === 1 ? "" : "s") + ".";
  }
  if (clean.invalid > 0) {
    msg += " Removed " + clean.invalid + " invalid match row" + (clean.invalid === 1 ? "" : "s") + ".";
  }
  SpreadsheetApp.getUi().alert(msg);
}

function ensureMatchesSheet_(ss) {
  var sh = ss.getSheetByName(MATCHES_SHEET);
  if (!sh) {
    sh = ss.insertSheet(MATCHES_SHEET);
  }
  if (sh.getLastRow() === 0) {
    sh.appendRow(MATCH_HEADERS);
    sh.getRange(1, 1, 1, MATCH_HEADERS.length)
      .setFontWeight("bold")
      .setBackground("#1C1C1E")
      .setFontColor("#FFFFFF");
    sh.setFrozenRows(1);
  }
  return sh;
}

function parseDurationToSec_(val) {
  if (val === null || val === undefined || val === "") return 0;
  if (typeof val === "number") {
    // Google Sheets time serial (fraction of a day) if < 1 and > 0
    if (val > 0 && val < 1) return Math.round(val * 86400);
    return Math.max(0, Math.round(val));
  }
  var s = String(val).trim();
  if (s.indexOf(":") !== -1) {
    var parts = s.split(":").map(function(x) { return parseInt(x, 10) || 0; });
    if (parts.length === 2) return parts[0] * 60 + parts[1];
    if (parts.length === 3) return parts[0] * 3600 + parts[1] * 60 + parts[2];
  }
  var n = parseInt(s, 10);
  return isNaN(n) ? 0 : Math.max(0, n);
}

function formatDuration_(sec) {
  sec = Math.max(0, Math.round(sec || 0));
  var h = Math.floor(sec / 3600);
  var m = Math.floor((sec % 3600) / 60);
  var s = sec % 60;
  if (h > 0) {
    return h + ":" + ("0" + m).slice(-2) + ":" + ("0" + s).slice(-2);
  }
  return m + ":" + ("0" + s).slice(-2);
}

function cleanField_(v) {
  return String(v || "").replace(/[\|\r\n]/g, " ").trim();
}

function isGenericPlayerName_(name) {
  var s = cleanField_(name);
  if (!s) return true;
  if (/^p\d+$/i.test(s)) return true;
  if (/^player\s*\d+$/i.test(s)) return true;
  return false;
}

var MATCH_ID_ALPHABET_ = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
var RANDOM_MATCH_ID_RE_ = /^M-[0-9A-HJKMNP-TV-Z]{4}-[0-9A-HJKMNP-TV-Z]{4}-[0-9A-HJKMNP-TV-Z]{4}$/i;

function isRandomMatchId_(id) {
  var s = cleanField_(id);
  return s ? RANDOM_MATCH_ID_RE_.test(s) : false;
}

function normalizeMatchId_(id) {
  var s = cleanField_(id);
  if (!s) return "";
  return isRandomMatchId_(s) ? s.toUpperCase() : s;
}

/**
 * Generates a unique 60-bit random Crockford Base32 MatchID ("M-XXXX-XXXX-XXXX",
 * 32^12 = 1.15 quintillion variations) matching the ESP32-S3 firmware format.
 */
function generateRandomMatchId_(existingIds) {
  for (var attempt = 0; attempt < 16; attempt++) {
    var chars = [];
    for (var i = 0; i < 12; i++) {
      chars.push(MATCH_ID_ALPHABET_.charAt(Math.floor(Math.random() * 32)));
    }
    var id = "M-" + chars.slice(0, 4).join("") + "-" +
             chars.slice(4, 8).join("") + "-" +
             chars.slice(8, 12).join("");
    if (!existingIds || !existingIds[id]) {
      return id;
    }
  }
  return "M-" + String(Date.now()).slice(-12);
}

/**
 * Legacy deterministic MatchID format used before v0.64, retained only for
 * backwards-compatible deduplication against older devices and legacy Sheet rows.
 */
function makeLegacyMatchId_(m) {
  var plist = m.players.map(function(p) { return p.toLowerCase(); }).join(",");
  return "T" + m.turns + "_D" + m.duration_sec + "_W" + m.winner.toLowerCase() + "_P" + plist;
}

/**
 * Canonical seat-order-independent fingerprint for deduplicating legacy matches
 * (without random MatchIDs) that share the exact same duration, winner, and
 * players + commanders.
 */
function makeMatchFingerprint_(m) {
  var pairs = [];
  for (var i = 0; i < m.players.length; i++) {
    var p = cleanField_(m.players[i]).toLowerCase();
    var c = cleanField_(m.commanders[i] || "").toLowerCase();
    if (p) pairs.push(p + ":" + c);
  }
  pairs.sort();
  var base = "D" + m.duration_sec + "_W" + cleanField_(m.winner).toLowerCase() + "_R" + pairs.join(",");
  if (!m.duration_sec) {
    base = "T" + m.turns + "_DT" + cleanField_(m.date || "") + "_" + base;
  }
  return base;
}

function parseMatchRow_(row) {
  var winner = cleanField_(row[4]);
  var players = [];
  var commanders = [];
  for (var p = 0; p < 6; p++) {
    var pn = cleanField_(row[6 + p * 2]);
    var cn = cleanField_(row[7 + p * 2]);
    if (pn) {
      players.push(pn);
      commanders.push(cn);
    }
  }
  if (!winner && players.length === 0) return null;
  if (!winner && players.length > 0) winner = players[0];
  if (players.length === 0) {
    players.push(winner);
    commanders.push(cleanField_(row[5]));
  }

  var winnerIdx = 0;
  var winnerCmdr = cleanField_(row[5]);
  for (var i = 0; i < players.length; i++) {
    if (players[i].toLowerCase() === winner.toLowerCase()) {
      winnerIdx = i;
      if (!winnerCmdr && commanders[i]) winnerCmdr = commanders[i];
      if (!commanders[i] && winnerCmdr) commanders[i] = winnerCmdr;
      break;
    }
  }

  var turns = parseInt(row[2], 10) || 1;
  var dur = parseDurationToSec_(row[3]);
  return {
    id: normalizeMatchId_(row[0]),
    date: row[1] ? String(row[1]) : "",
    turns: turns,
    duration_sec: dur,
    winner: winner,
    winner_cmdr: winnerCmdr,
    winner_idx: winnerIdx,
    players: players,
    commanders: commanders,
    to: [row[18] || "", row[19] || "", row[20] || "", row[21] || ""]
  };
}

/**
 * Validates that the recorded winner is actually in the match and that if a
 * winning commander is recorded alongside seat commanders, it matches a
 * commander actually played in the game (and the winner's own seat if filled).
 */
function isValidMatch_(m) {
  if (!m || !m.winner || !m.players || m.players.length === 0) return false;
  var wLower = cleanField_(m.winner).toLowerCase();
  var wCmdrLower = cleanField_(m.winner_cmdr || "").toLowerCase();
  var winnerSeat = -1;
  var anyCmdr = false;
  var cmdrInGame = false;
  for (var i = 0; i < m.players.length; i++) {
    var pn = cleanField_(m.players[i]).toLowerCase();
    var cn = cleanField_(m.commanders[i] || "").toLowerCase();
    if (pn === wLower && winnerSeat === -1) winnerSeat = i;
    if (cn) {
      anyCmdr = true;
      if (wCmdrLower && cn === wCmdrLower) cmdrInGame = true;
    }
  }
  if (winnerSeat === -1) return false;
  if (wCmdrLower && anyCmdr) {
    if (!cmdrInGame) return false;
    var seatCmdr = cleanField_(m.commanders[winnerSeat] || "").toLowerCase();
    if (seatCmdr && seatCmdr !== wCmdrLower) return false;
  }
  return true;
}

function scoreMatchCompleteness_(m) {
  var score = 0;
  var wto = parseInt(m.to[0], 10) || 0;
  if (wto >= 1 && wto <= 4) score += 4;
  for (var t = 1; t < 4; t++) {
    var tv = parseInt(m.to[t], 10) || 0;
    if (tv >= 1 && tv <= 4) score += 1;
  }
  if (m.date) score += 1;
  if (m.winner_cmdr) score += 1;
  if (isRandomMatchId_(m.id)) score += 2;
  if (m.players) {
    for (var p = 0; p < m.players.length; p++) {
      if (!isGenericPlayerName_(m.players[p])) score += 2;
      if (m.commanders && cleanField_(m.commanders[p])) score += 1;
    }
  }
  return score;
}

/**
 * Removes invalid matches (winner or winning commander not actually in the game)
 * and duplicate rows:
 * - Always deduplicates rows sharing the exact same MatchID.
 * - For legacy rows without random M-XXXX-XXXX-XXXX MatchIDs, also deduplicates
 *   by canonical fingerprint (duration + winner + players/commanders).
 * - Distinct random MatchIDs are NEVER collapsed together even if two games
 *   share the same turn count and duration.
 */
function cleanMatchesSheet_(sh) {
  var lastRow = sh.getLastRow();
  if (lastRow < 2) return { duplicates: 0, invalid: 0 };
  var vals = sh.getRange(2, 1, lastRow - 1, MATCH_HEADERS.length).getValues();

  var keptById = {};
  var keptByLegacyFp = {};
  var deleteSet = {};
  var dupCount = 0;
  var invalidCount = 0;

  for (var r = 0; r < vals.length; r++) {
    var sheetRow = r + 2;
    var m = parseMatchRow_(vals[r]);
    if (!m) continue;
    if (!isValidMatch_(m)) {
      deleteSet[sheetRow] = true;
      invalidCount++;
      continue;
    }
    var hasRandId = isRandomMatchId_(m.id);
    var mid = m.id || makeLegacyMatchId_(m);
    var fp = makeMatchFingerprint_(m);
    var sc = scoreMatchCompleteness_(m);

    var prev = keptById[mid] || (!hasRandId ? keptByLegacyFp[fp] : null);
    if (prev) {
      dupCount++;
      if (sc > prev.score) {
        deleteSet[prev.row] = true;
        var entry = { row: sheetRow, score: sc };
        keptById[mid] = entry;
        if (!hasRandId) keptByLegacyFp[fp] = entry;
      } else {
        deleteSet[sheetRow] = true;
      }
    } else {
      var firstEntry = { row: sheetRow, score: sc };
      keptById[mid] = firstEntry;
      if (!hasRandId) keptByLegacyFp[fp] = firstEntry;
    }
  }

  var rowsToDelete = Object.keys(deleteSet).map(function(k) { return parseInt(k, 10); });
  if (rowsToDelete.length > 0) {
    rowsToDelete.sort(function(a, b) { return b - a; }); // bottom-up
    for (var i = 0; i < rowsToDelete.length; i++) {
      sh.deleteRow(rowsToDelete[i]);
    }
  }
  return { duplicates: dupCount, invalid: invalidCount };
}

function readAllMatches_(sh) {
  var lastRow = sh.getLastRow();
  if (lastRow < 2) return [];
  var vals = sh.getRange(2, 1, lastRow - 1, MATCH_HEADERS.length).getValues();
  var out = [];
  var seenIds = {};

  for (var r0 = 0; r0 < vals.length; r0++) {
    var existingId = normalizeMatchId_(vals[r0][0]);
    if (existingId) seenIds[existingId] = true;
  }

  for (var r = 0; r < vals.length; r++) {
    var m = parseMatchRow_(vals[r]);
    if (!m) continue;
    if (!m.id) {
      m.id = generateRandomMatchId_(seenIds);
      seenIds[m.id] = true;
      sh.getRange(r + 2, 1).setValue(m.id);
    }
    out.push(m);
  }
  return out;
}

function computeOverall_(matches) {
  var pMap = {};
  var cMap = {};
  var totalDur = 0;
  var totalTurns = 0;
  var toGames = [0, 0, 0, 0];
  var toWins = [0, 0, 0, 0];
  var toTracked = 0;

  for (var i = 0; i < matches.length; i++) {
    var m = matches[i];
    totalDur += m.duration_sec;
    totalTurns += m.turns;

    var wto = parseInt(m.to && m.to[0], 10) || 0;
    if (wto >= 1 && wto <= 4) {
      toTracked++;
      toWins[wto - 1]++;
      var pcN = Math.min(m.players.length, 4);
      if (pcN < wto) pcN = wto;
      for (var t = 0; t < pcN; t++) {
        toGames[t]++;
      }
    }

    var seenP = {};
    for (var s = 0; s < m.players.length; s++) {
      var pn = m.players[s];
      if (pn && !seenP[pn]) {
        seenP[pn] = true;
        if (!pMap[pn]) pMap[pn] = { name: pn, games: 0, wins: 0 };
        pMap[pn].games++;
        if (pn.toLowerCase() === m.winner.toLowerCase()) pMap[pn].wins++;
      }
      var cn = m.commanders[s];
      if (cn) {
        if (!cMap[cn]) cMap[cn] = { name: cn, games: 0, wins: 0 };
        cMap[cn].games++;
        if (s === m.winner_idx) cMap[cn].wins++;
      }
    }
  }

  function sortDesc(map) {
    return Object.keys(map).map(function(k) { return map[k]; }).sort(function(a, b) {
      // Qualified (3+ games) rank ahead of small-sample decks; within tier, Bayesian 25% prior
      var qa = a.games >= 3 ? 1 : 0;
      var qb = b.games >= 3 ? 1 : 0;
      if (qb !== qa) return qb - qa;
      var sa = (a.wins + 0.75) / (a.games + 3.0);
      var sb = (b.wins + 0.75) / (b.games + 3.0);
      if (sb !== sa) return sb - sa;
      if (b.wins !== a.wins) return b.wins - a.wins;
      return b.games - a.games;
    });
  }

  var toLabels = ["1st", "2nd", "3rd", "4th"];
  var turnOrder = [];
  for (var k = 0; k < 4; k++) {
    turnOrder.push({
      pos: k + 1,
      label: toLabels[k],
      games: toGames[k],
      wins: toWins[k]
    });
  }

  return {
    total_matches: matches.length,
    avg_dur: matches.length ? Math.round(totalDur / matches.length) : 0,
    avg_turns: matches.length ? Number((totalTurns / matches.length).toFixed(1)) : 0,
    turn_order_tracked: toTracked,
    turn_order: turnOrder,
    players: sortDesc(pMap),
    commanders: sortDesc(cMap)
  };
}

function rebuildOverallSheet_(ss, matches) {
  var sh = ss.getSheetByName(OVERALL_SHEET);
  if (!sh) sh = ss.insertSheet(OVERALL_SHEET);
  sh.clear();

  var ov = computeOverall_(matches);
  var rows = [];
  rows.push(["Rotary Life Counter — Overall Stats", "", "", "", "", ""]);
  rows.push(["Total Matches", ov.total_matches, "Avg Duration", formatDuration_(ov.avg_dur), "", ""]);
  rows.push(["Avg Turns", ov.avg_turns, "Last Synced", new Date().toISOString().slice(0, 16).replace("T", " "), "", ""]);
  rows.push(["", "", "", "", "", ""]);

  // Top 3 Commanders (3+ games qualification, Bayesian 25% pod prior)
  var top3HeaderRow = rows.length + 1;
  rows.push(["Top 3 Commanders (3+G)", "Commander", "Games", "Wins", "Win Rate", "Weighted Score"]);
  var hasQual = ov.commanders.some(function(c) { return c.games >= 3; });
  var topList = ov.commanders.filter(function(c) { return !hasQual || c.games >= 3; }).slice(0, 3);
  var top3StartRow = rows.length + 1;
  for (var t = 0; t < topList.length; t++) {
    var tc = topList[t];
    var tpct = tc.games ? tc.wins / tc.games : 0;
    var tw = (tc.wins + 0.75) / (tc.games + 3.0);
    rows.push(["#" + (t + 1), tc.name, tc.games, tc.wins, tpct, tw]);
  }
  rows.push(["", "", "", "", "", ""]);

  // Win Rate by Turn Order (1st..4th)
  var turnOrderHeaderRow = rows.length + 1;
  rows.push(["Win Rate by Turn Order", "Games", "Wins", "Win Rate", "Tracked Matches", ""]);
  var turnOrderStartRow = rows.length + 1;
  for (var toIdx = 0; toIdx < ov.turn_order.length; toIdx++) {
    var entry = ov.turn_order[toIdx];
    var toPct = entry.games ? entry.wins / entry.games : 0;
    rows.push([
      entry.label + " Turn",
      entry.games,
      entry.wins,
      toPct,
      toIdx === 0 ? ov.turn_order_tracked : "",
      ""
    ]);
  }
  rows.push(["", "", "", "", "", ""]);

  // Player Leaderboard
  var playerHeaderRow = rows.length + 1;
  rows.push(["Player", "Games", "Wins", "Win Rate", "Weighted Score", ""]);
  var playerStartRow = rows.length + 1;
  for (var i = 0; i < ov.players.length; i++) {
    var p = ov.players[i];
    var pct = p.games ? p.wins / p.games : 0;
    var pw = (p.wins + 0.75) / (p.games + 3.0);
    rows.push([p.name, p.games, p.wins, pct, pw, ""]);
  }
  rows.push(["", "", "", "", "", ""]);

  // Commander Leaderboard
  var cmdrHeaderRow = rows.length + 1;
  rows.push(["Commander", "Games", "Wins", "Win Rate", "Weighted Score", "Qualified (3+G)"]);
  var cmdrStartRow = rows.length + 1;
  for (var j = 0; j < ov.commanders.length; j++) {
    var c = ov.commanders[j];
    var cpct = c.games ? c.wins / c.games : 0;
    var cw = (c.wins + 0.75) / (c.games + 3.0);
    rows.push([c.name, c.games, c.wins, cpct, cw, c.games >= 3 ? "Yes" : "No (<3G)"]);
  }

  sh.getRange(1, 1, rows.length, 6).setValues(rows);

  // Explicit number formatting so Games/Wins cells can never inherit % formatting
  sh.getRange(2, 2).setNumberFormat("0");   // Total Matches
  sh.getRange(3, 2).setNumberFormat("0.0"); // Avg Turns
  sh.getRange(2, 4).setNumberFormat("@");   // Avg Duration text

  if (topList.length > 0) {
    sh.getRange(top3StartRow, 3, topList.length, 2).setNumberFormat("0");    // Games, Wins
    sh.getRange(top3StartRow, 5, topList.length, 1).setNumberFormat("0%");   // Win Rate
    sh.getRange(top3StartRow, 6, topList.length, 1).setNumberFormat("0.0%"); // Weighted Score
  }

  sh.getRange(turnOrderStartRow, 2, ov.turn_order.length, 2).setNumberFormat("0");  // Games, Wins
  sh.getRange(turnOrderStartRow, 4, ov.turn_order.length, 1).setNumberFormat("0%"); // Win Rate
  sh.getRange(turnOrderStartRow, 5, 1, 1).setNumberFormat("0");                     // Tracked Matches

  if (ov.players.length > 0) {
    sh.getRange(playerStartRow, 2, ov.players.length, 2).setNumberFormat("0");    // Games, Wins
    sh.getRange(playerStartRow, 4, ov.players.length, 1).setNumberFormat("0%");   // Win Rate
    sh.getRange(playerStartRow, 5, ov.players.length, 1).setNumberFormat("0.0%"); // Weighted Score
  }

  if (ov.commanders.length > 0) {
    sh.getRange(cmdrStartRow, 2, ov.commanders.length, 2).setNumberFormat("0");    // Games, Wins
    sh.getRange(cmdrStartRow, 4, ov.commanders.length, 1).setNumberFormat("0%");   // Win Rate
    sh.getRange(cmdrStartRow, 5, ov.commanders.length, 1).setNumberFormat("0.0%"); // Weighted Score
  }

  sh.getRange(1, 1, 1, 6).setFontWeight("bold").setBackground("#1C1C1E").setFontColor("#FFFFFF");
  sh.getRange(top3HeaderRow, 1, 1, 6).setFontWeight("bold").setBackground("#3A2E0A").setFontColor("#FFD60A");
  sh.getRange(turnOrderHeaderRow, 1, 1, 6).setFontWeight("bold").setBackground("#1A3548").setFontColor("#64D2FF");
  sh.getRange(playerHeaderRow, 1, 1, 6).setFontWeight("bold").setBackground("#2C2C2E").setFontColor("#FFFFFF");
  sh.getRange(cmdrHeaderRow, 1, 1, 6).setFontWeight("bold").setBackground("#2C2C2E").setFontColor("#FFFFFF");
  return ov;
}


function ensureDecksSheet_(ss, matches) {
  var sh = ss.getSheetByName(DECKS_SHEET);
  var isNew = false;
  if (!sh) {
    sh = ss.insertSheet(DECKS_SHEET);
    isNew = true;
  }
  if (sh.getLastRow() === 0) {
    sh.appendRow(["Player", "Commander"]);
    sh.getRange(1, 1, 1, 2)
      .setFontWeight("bold")
      .setBackground("#1C1C1E")
      .setFontColor("#FFFFFF");
    sh.setFrozenRows(1);
    isNew = true;
  }
  // Auto-seed once from majority-owner match history if the Decks tab is empty
  if (isNew && matches && matches.length > 0 && sh.getLastRow() < 2) {
    var playCounts = {}; // cmdrLower -> { name, byPlayer: { pLower: { name, count } } }
    for (var i = 0; i < matches.length; i++) {
      var m = matches[i];
      for (var s = 0; s < m.players.length; s++) {
        var pn = cleanField_(m.players[s]);
        var cn = cleanField_(m.commanders[s]);
        if (!pn || !cn) continue;
        var ck = cn.toLowerCase();
        var pk = pn.toLowerCase();
        if (!playCounts[ck]) playCounts[ck] = { name: cn, byPlayer: {} };
        if (!playCounts[ck].byPlayer[pk]) playCounts[ck].byPlayer[pk] = { name: pn, count: 0 };
        playCounts[ck].byPlayer[pk].count++;
      }
    }
    var seedRows = [];
    Object.keys(playCounts).forEach(function(ck) {
      var entry = playCounts[ck];
      var bestP = null;
      var bestCnt = 0;
      Object.keys(entry.byPlayer).forEach(function(pk) {
        if (entry.byPlayer[pk].count > bestCnt) {
          bestCnt = entry.byPlayer[pk].count;
          bestP = entry.byPlayer[pk].name;
        }
      });
      if (bestP) seedRows.push([bestP, entry.name]);
    });
    seedRows.sort(function(a, b) {
      var cmp = a[0].toLowerCase().localeCompare(b[0].toLowerCase());
      return cmp !== 0 ? cmp : a[1].toLowerCase().localeCompare(b[1].toLowerCase());
    });
    if (seedRows.length > 0) {
      sh.getRange(2, 1, seedRows.length, 2).setValues(seedRows);
    }
  }
  return sh;
}

function readAllDecks_(sh) {
  var lastRow = sh.getLastRow();
  if (lastRow < 2) return [];
  var vals = sh.getRange(2, 1, lastRow - 1, 2).getValues();
  var out = [];
  var seen = {};
  for (var r = 0; r < vals.length; r++) {
    var pn = cleanField_(vals[r][0]);
    var cn = cleanField_(vals[r][1]);
    if (!pn || !cn) continue;
    var key = pn.toLowerCase() + "|" + cn.toLowerCase();
    if (seen[key]) continue;
    seen[key] = true;
    out.push({ player: pn, commander: cn });
  }
  return out;
}

function mergeIncomingDecks_(sh, incomingDecks) {
  if (!incomingDecks || !incomingDecks.length) return;
  var existing = readAllDecks_(sh);
  var seen = {};
  for (var i = 0; i < existing.length; i++) {
    seen[existing[i].player.toLowerCase() + "|" + existing[i].commander.toLowerCase()] = true;
  }
  var toAdd = [];
  for (var k = 0; k < incomingDecks.length; k++) {
    var d = incomingDecks[k];
    if (!d) continue;
    var pn = cleanField_(d.p || d.player);
    var cn = cleanField_(d.c || d.commander);
    if (!pn || !cn) continue;
    if (isGenericPlayerName_(pn)) continue;
    var key = pn.toLowerCase() + "|" + cn.toLowerCase();
    if (seen[key]) continue;
    seen[key] = true;
    toAdd.push([pn, cn]);
  }
  if (toAdd.length > 0) {
    sh.getRange(sh.getLastRow() + 1, 1, toAdd.length, 2).setValues(toAdd);
  }
}

function buildCompactResponse_(matches, ov, decks) {
  var lines = [];
  lines.push("OK|" + ov.total_matches);

  // Send most recent matches first (up to MAX_RETURN_MATCHES)
  var start = Math.max(0, matches.length - MAX_RETURN_MATCHES);
  for (var i = matches.length - 1; i >= start; i--) {
    var m = matches[i];
    var fields = [
      "M",
      m.duration_sec,
      m.turns,
      m.winner_idx,
      m.players.length,
      cleanField_(m.winner),
      cleanField_(m.winner_cmdr)
    ];
    for (var s = 0; s < m.players.length && s < 6; s++) {
      fields.push(cleanField_(m.players[s]));
      fields.push(cleanField_(m.commanders[s]));
    }
    for (var t = 0; t < 4; t++) {
      fields.push((m.to && m.to[t]) ? String(m.to[t]) : "");
    }
    fields.push(cleanField_(m.id));
    lines.push(fields.join("|"));
  }

  for (var p = 0; p < ov.players.length && p < 32; p++) {
    lines.push("P|" + cleanField_(ov.players[p].name) + "|" + ov.players[p].games + "|" + ov.players[p].wins);
  }
  for (var c = 0; c < ov.commanders.length && c < 32; c++) {
    lines.push("C|" + cleanField_(ov.commanders[c].name) + "|" + ov.commanders[c].games + "|" + ov.commanders[c].wins);
  }

  if (ov.turn_order && ov.turn_order.length > 0) {
    for (var toIdx = 0; toIdx < ov.turn_order.length; toIdx++) {
      var te = ov.turn_order[toIdx];
      if (te.games > 0) {
        lines.push("T|" + te.pos + "|" + te.games + "|" + te.wins);
      }
    }
  }

  if (decks && decks.length > 0) {
    for (var d = 0; d < decks.length && d < 120; d++) {
      lines.push("D|" + cleanField_(decks[d].player) + "|" + cleanField_(decks[d].commander));
    }
  }

  return ContentService.createTextOutput(lines.join("\n"))
    .setMimeType(ContentService.MimeType.TEXT);
}

function doGet(e) {
  var ss = SpreadsheetApp.getActiveSpreadsheet();
  var sh = ensureMatchesSheet_(ss);
  var matches = readAllMatches_(sh);
  var decks = readAllDecks_(ensureDecksSheet_(ss, matches));
  var ov = computeOverall_(matches);
  return buildCompactResponse_(matches, ov, decks);
}

function doPost(e) {
  var ss = SpreadsheetApp.getActiveSpreadsheet();
  var sh = ensureMatchesSheet_(ss);
  // Clean any pre-existing invalid or duplicate rows before checking incoming matches
  cleanMatchesSheet_(sh);
  var existing = readAllMatches_(sh);
  var knownIds = {};
  var knownFps = {};
  var knownLegacyFps = {};
  for (var i = 0; i < existing.length; i++) {
    var eid = normalizeMatchId_(existing[i].id);
    var efp = makeMatchFingerprint_(existing[i]);
    if (eid) knownIds[eid] = true;
    knownFps[efp] = true;
    if (!isRandomMatchId_(eid)) knownLegacyFps[efp] = true;
  }

  var payload = {};
  try {
    if (e && e.postData && e.postData.contents) {
      payload = JSON.parse(e.postData.contents);
    }
  } catch (err) {
    payload = {};
  }

  var incoming = payload.matches || [];
  var today = Utilities.formatDate(new Date(), Session.getScriptTimeZone(), "yyyy-MM-dd");

  // Incoming from Knobby is newest-first; append oldest-first so Sheet is chronological
  for (var k = incoming.length - 1; k >= 0; k--) {
    var im = incoming[k];
    if (!im || !im.winner) continue;
    var norm = {
      date: today,
      turns: parseInt(im.turns, 10) || 1,
      duration_sec: parseDurationToSec_(im.dur),
      winner: cleanField_(im.winner),
      winner_cmdr: cleanField_(im.wcmdr),
      players: (im.players || []).map(cleanField_),
      commanders: (im.cmdrs || []).map(cleanField_)
    };
    if (!isValidMatch_(norm)) continue;

    var incomingId = normalizeMatchId_(im.id);
    var fp = makeMatchFingerprint_(norm);
    var mid = "";

    if (incomingId) {
      if (knownIds[incomingId]) continue;
      if (isRandomMatchId_(incomingId)) {
        // Distinct random MatchIDs are preserved even if turns/duration match another game;
        // only guard against duplicating an existing pre-v0.64 legacy row.
        if (knownLegacyFps[fp]) continue;
      } else {
        if (knownFps[fp]) continue;
      }
      mid = incomingId;
    } else {
      // Legacy device (pre-v0.64) or migrated local match without random ID yet
      var legacyId = makeLegacyMatchId_(norm);
      if (knownIds[legacyId] || knownFps[fp]) continue;
      mid = generateRandomMatchId_(knownIds);
    }

    norm.id = mid;
    knownIds[mid] = true;
    knownFps[fp] = true;
    if (!isRandomMatchId_(mid)) knownLegacyFps[fp] = true;

    var row = [mid, today, norm.turns, norm.duration_sec, norm.winner, norm.winner_cmdr];
    for (var s = 0; s < 6; s++) {
      row.push(norm.players[s] || "");
      row.push(norm.commanders[s] || "");
    }
    var toArr = im.to || [];
    for (var t = 0; t < 4; t++) {
      row.push(toArr[t] ? parseInt(toArr[t], 10) || "" : "");
    }
    sh.appendRow(row);
  }

  var allMatches = readAllMatches_(sh);
  var decksSh = ensureDecksSheet_(ss, allMatches);
  mergeIncomingDecks_(decksSh, payload.decks || []);
  var decks = readAllDecks_(decksSh);
  // Automatically recalculate & rewrite the Overall tab on every Sync
  var ov = rebuildOverallSheet_(ss, allMatches);
  return buildCompactResponse_(allMatches, ov, decks);
}
