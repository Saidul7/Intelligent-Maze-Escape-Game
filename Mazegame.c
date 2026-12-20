/* ============================================================================
 *  INTELLIGENT MAZE ESCAPE GAME
 *  CSE 0613 111L - Structured Programming Lab  (Project 1)
 *
 *  Language : C (C99)
 *  Build    : gcc -std=c99 -Wall -Wextra -o maze maze.c
 *  Run      : ./maze      (keep level1.txt, level2.txt, level3.txt beside it)
 *
 *  Code map (matches the suggested 3-member split):
 *    [M1] Member 1 : maze generation, level loading, map drawing, player movement
 *    [M2] Member 2 : BFS path-finding, enemy movement, collision detection, hint
 *    [M3] Member 3 : health / score / timer, save-load, leaderboard, menus, integration
 * ========================================================================== */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

/* ------------------------------ constants -------------------------------- */
#define MAX_R        41            /* largest supported maze (rows)          */
#define MAX_C        41            /* largest supported maze (columns)       */
#define MIN_SIZE     15            /* spec: at least 15 x 15                 */
#define MAX_ENEMIES  5             /* spec: 1-5 enemies                      */
#define MAX_PATH     (MAX_R * MAX_C)
#define FOG_RADIUS   3
#define START_HEALTH 100
#define HINT_COST    10
#define TOP_N        10
#define SAVE_FILE    "savegame.dat"
#define BOARD_FILE   "leaderboard.txt"
#define SAVE_MAGIC   0x4D415A32u   /* "MAZ2": detects wrong / corrupt files  */

/* -------------------------------- enums ---------------------------------- */
typedef enum { T_FLOOR, T_WALL, T_TRAP, T_HEALTH, T_COIN, T_KEY, T_DOOR, T_EXIT } Tile;
typedef enum { EASY, MEDIUM, HARD } Difficulty;
typedef enum { PLAYING, WON, DEAD, TIMEOUT, QUIT } GameState;
typedef enum { PATROL, CHASE } EnemyType;

/* ------------------------- union: tile effects --------------------------- */
/* A tile only ever needs ONE number, and what it means depends on the tile's
 * type. A union stores all three meanings in the memory of a single int.    */
union TileEffect {
    int trap_damage;    /* used when type == T_TRAP   */
    int health_bonus;   /* used when type == T_HEALTH */
    int coin_value;     /* used when type == T_COIN   */
};

/* ------------------------------ structures ------------------------------- */
typedef struct { Tile type; union TileEffect fx; } Cell;
typedef struct { int r, c; } Pos;
typedef struct { Pos pos; int health, score, keys, moves; } Player;
typedef struct { Pos pos; EnemyType type; } Enemy;

typedef struct {
    Cell       grid[MAX_R][MAX_C];       /* 2-D array of structs            */
    int        rows, cols;
    Player     player;
    Enemy      enemies[MAX_ENEMIES];
    int        enemyCount;
    Pos        start, exit;
    Difficulty diff;
    int        elapsedBase;              /* seconds already played (save)   */
    time_t     startTime;                /* when this session started       */
    int        fogOn;
    int        hintsUsed;
    char       name[24];
} Game;            /* contains no pointers, so it can be saved with 1 fwrite */

typedef struct {
    const char *name;
    int rows, cols, enemies, speed, timeLimit, damage, range, traps, packs, coins;
} DiffCfg;

/* Difficulty table: size, enemy count, enemy speed (enemy moves once every
 * `speed` player moves), time limit, damage, chase range, item counts.      */
static const DiffCfg CFG[3] = {
    /* name    rows cols en spd time dmg rng trap pack coin */
    { "Easy",   15,  15, 1, 4, 300, 10,  8,  6,  5, 12 },
    { "Medium", 21,  25, 3, 3, 240, 15, 12, 14,  6, 20 },
    { "Hard",   25,  35, 5, 2, 200, 20, 18, 26,  7, 28 }
};

static const int DR[4] = { -1, 1, 0, 0 };
static const int DC[4] = { 0, 0, -1, 1 };

/* ============================ small utilities ============================ */
static void clearScreen(void) {
#ifdef _WIN32
    system("cls");
#else
    system("clear");
#endif
}

static int readLine(char *buf, int size) {
    if (!fgets(buf, size, stdin)) return 0;
    buf[strcspn(buf, "\r\n")] = '\0';
    return 1;
}

static int readInt(const char *prompt, int lo, int hi) {
    char buf[64];
    int v;
    for (;;) {
        printf("%s", prompt);
        if (!readLine(buf, sizeof buf)) return -1;            /* EOF */
        if (sscanf(buf, "%d", &v) == 1 && v >= lo && v <= hi) return v;
        printf("  Please enter a number from %d to %d.\n", lo, hi);
    }
}

static void waitEnter(void) {
    char buf[8];
    printf("Press Enter to continue...");
    readLine(buf, sizeof buf);
}

static void addMsg(char *msg, const char *text) {
    size_t used = strlen(msg);
    if (used > 0 && used + 4 < 190) strcat(msg, " | ");
    strncat(msg, text, 190 - strlen(msg));
}

static int inBounds(const Game *g, int r, int c) {
    return r >= 0 && r < g->rows && c >= 0 && c < g->cols;
}

static int samePos(Pos a, Pos b) { return a.r == b.r && a.c == b.c; }

static int elapsed(const Game *g) {
    return g->elapsedBase + (int)difftime(time(NULL), g->startTime);
}

/* Set a tile's type and fill the matching member of the union. */
static void setTile(Cell *cell, Tile t) {
    cell->type = t;
    cell->fx.coin_value = 0;
    switch (t) {
        case T_TRAP:   cell->fx.trap_damage  = 10; break;
        case T_HEALTH: cell->fx.health_bonus = 25; break;
        case T_COIN:   cell->fx.coin_value   = 10; break;
        default: break;
    }
}

static char tileChar(Tile t) {
    switch (t) {
        case T_WALL:   return '#';
        case T_TRAP:   return '^';
        case T_HEALTH: return '+';
        case T_COIN:   return '$';
        case T_KEY:    return 'K';
        case T_DOOR:   return 'D';
        case T_EXIT:   return 'E';
        default:       return ' ';
    }
}

/* ===================== [M2] BFS PATH-FINDING (array queue) =============== */
static int passable(const Game *g, int r, int c, int canOpenDoors) {
    if (!inBounds(g, r, c)) return 0;
    Tile t = g->grid[r][c].type;
    if (t == T_WALL) return 0;
    if (t == T_DOOR && !canOpenDoors) return 0;
    return 1;
}

/* Breadth-first search from `from`. Fills dist[][] (-1 = unreachable) and
 * parent[][] so a shortest path can be rebuilt. The queue is a plain array
 * with head/tail indices - no library needed.                              */
static void bfsCore(const Game *g, Pos from, int canOpen,
                    int dist[MAX_R][MAX_C], Pos parent[MAX_R][MAX_C]) {
    Pos queue[MAX_PATH];
    int head = 0, tail = 0;
    for (int r = 0; r < MAX_R; r++)
        for (int c = 0; c < MAX_C; c++) dist[r][c] = -1;
    dist[from.r][from.c] = 0;
    queue[tail++] = from;
    while (head < tail) {
        Pos p = queue[head++];
        for (int d = 0; d < 4; d++) {
            int nr = p.r + DR[d], nc = p.c + DC[d];
            if (passable(g, nr, nc, canOpen) && dist[nr][nc] == -1) {
                dist[nr][nc] = dist[p.r][p.c] + 1;
                parent[nr][nc] = p;
                queue[tail++] = (Pos){ nr, nc };
            }
        }
    }
}

/* Shortest path from -> to. Returns number of steps (-1 if none).
 * path[0..len-1] holds the cells to walk, excluding `from`. path may be NULL. */
static int bfsPath(const Game *g, Pos from, Pos to, int canOpen, Pos *path) {
    int dist[MAX_R][MAX_C];
    Pos parent[MAX_R][MAX_C];
    bfsCore(g, from, canOpen, dist, parent);
    int len = dist[to.r][to.c];
    if (len < 0 || !path) return len;
    Pos cur = to;
    for (int i = len - 1; i >= 0; i--) {
        path[i] = cur;
        cur = parent[cur.r][cur.c];
    }
    return len;
}

/* ================== [M1] MAZE GENERATION (DFS / backtracking) ============ */
static void generateMaze(Game *g) {
    static const int sr[4] = { -2, 2, 0, 0 }, sc[4] = { 0, 0, -2, 2 };
    int n = g->rows, m = g->cols;
    Pos stack[MAX_PATH];
    int top = 0;

    for (int r = 0; r < n; r++)
        for (int c = 0; c < m; c++) setTile(&g->grid[r][c], T_WALL);

    setTile(&g->grid[1][1], T_FLOOR);
    stack[top++] = (Pos){ 1, 1 };

    while (top > 0) {                       /* explicit stack = backtracking */
        Pos cur = stack[top - 1];
        int opts[4], k = 0;
        for (int d = 0; d < 4; d++) {
            int nr = cur.r + sr[d], nc = cur.c + sc[d];
            if (nr > 0 && nr < n - 1 && nc > 0 && nc < m - 1 &&
                g->grid[nr][nc].type == T_WALL)
                opts[k++] = d;
        }
        if (k == 0) { top--; continue; }    /* dead end: backtrack */
        int d = opts[rand() % k];
        setTile(&g->grid[cur.r + sr[d] / 2][cur.c + sc[d] / 2], T_FLOOR);
        setTile(&g->grid[cur.r + sr[d]][cur.c + sc[d]], T_FLOOR);
        stack[top++] = (Pos){ cur.r + sr[d], cur.c + sc[d] };
    }

    /* Knock out a few inner walls so the maze has loops (more interesting
     * for chasing enemies). Walls between two floor cells only.            */
    int extra = (n * m) / 40;
    for (int tries = 0; tries < extra * 20 && extra > 0; tries++) {
        int r = 1 + rand() % (n - 2), c = 1 + rand() % (m - 2);
        if (g->grid[r][c].type == T_WALL &&
            ((r % 2 == 1 && c % 2 == 0) || (r % 2 == 0 && c % 2 == 1))) {
            setTile(&g->grid[r][c], T_FLOOR);
            extra--;
        }
    }

    g->start = (Pos){ 1, 1 };
    g->exit  = (Pos){ n - 2, m - 2 };
    setTile(&g->grid[g->exit.r][g->exit.c], T_EXIT);
}

static void placeRandom(Game *g, Tile t, int count) {
    int placed = 0;
    for (int tries = 0; placed < count && tries < 8000; tries++) {
        int r = rand() % g->rows, c = rand() % g->cols;
        Pos p = { r, c };
        if (g->grid[r][c].type == T_FLOOR && !samePos(p, g->start) &&
            abs(r - g->start.r) + abs(c - g->start.c) >= 3) {
            setTile(&g->grid[r][c], t);
            placed++;
        }
    }
}

/* Put a locked door on the shortest route to the exit, then hide its key
 * somewhere reachable WITHOUT passing the door - the exit stays reachable. */
static void placeDoorAndKey(Game *g) {
    Pos path[MAX_PATH];
    int len = bfsPath(g, g->start, g->exit, 1, path);
    if (len < 6) return;
    Pos d = path[len / 2];
    setTile(&g->grid[d.r][d.c], T_DOOR);

    int dist[MAX_R][MAX_C];
    Pos parent[MAX_R][MAX_C], cand[MAX_PATH];
    int k = 0;
    bfsCore(g, g->start, 0, dist, parent);          /* door treated as wall */
    for (int r = 0; r < g->rows; r++)
        for (int c = 0; c < g->cols; c++)
            if (dist[r][c] >= 3 && g->grid[r][c].type == T_FLOOR)
                cand[k++] = (Pos){ r, c };
    if (k == 0) { setTile(&g->grid[d.r][d.c], T_FLOOR); return; }
    Pos kp = cand[rand() % k];
    setTile(&g->grid[kp.r][kp.c], T_KEY);
}

static int enemyAt(const Game *g, int r, int c) {
    for (int i = 0; i < g->enemyCount; i++)
        if (g->enemies[i].pos.r == r && g->enemies[i].pos.c == c) return i;
    return -1;
}

static void placeEnemies(Game *g) {
    const DiffCfg *cfg = &CFG[g->diff];
    g->enemyCount = cfg->enemies;
    for (int i = 0; i < g->enemyCount; i++) {
        int minDist = 8;
        for (int tries = 0; tries < 4000; tries++) {
            if (tries == 2000) minDist = 3;
            int r = rand() % g->rows, c = rand() % g->cols;
            if (g->grid[r][c].type == T_FLOOR && enemyAt(g, r, c) < 0 &&
                abs(r - g->start.r) + abs(c - g->start.c) >= minDist) {
                g->enemies[i].pos = (Pos){ r, c };
                break;
            }
        }
        g->enemies[i].type = (i % 2 == 0) ? CHASE : PATROL;   /* 2 behaviours */
    }
}

/* Load a predefined level from level<N>.txt.
 * File format: first line "rows cols", then one text line per maze row.
 *   # wall  . floor  S start  E exit  ^ trap  + health  $ coin  K key  D door */
static int loadLevelFile(Game *g, int level) {
    char fname[32], line[256];
    int rows, cols, hasS = 0, hasE = 0;
    snprintf(fname, sizeof fname, "level%d.txt", level);
    FILE *f = fopen(fname, "r");
    if (!f) return 0;
    if (!fgets(line, sizeof line, f) || sscanf(line, "%d %d", &rows, &cols) != 2 ||
        rows < MIN_SIZE || rows > MAX_R || cols < MIN_SIZE || cols > MAX_C)
        goto fail;
    memset(g->grid, 0, sizeof g->grid);
    g->rows = rows;
    g->cols = cols;
    for (int r = 0; r < rows; r++) {
        if (!fgets(line, sizeof line, f) || (int)strlen(line) < cols) goto fail;
        for (int c = 0; c < cols; c++) {
            Tile t = T_FLOOR;
            switch (line[c]) {
                case '#': t = T_WALL;   break;
                case '.': case ' ': t = T_FLOOR; break;
                case '^': t = T_TRAP;   break;
                case '+': t = T_HEALTH; break;
                case '$': t = T_COIN;   break;
                case 'K': t = T_KEY;    break;
                case 'D': t = T_DOOR;   break;
                case 'S': g->start = (Pos){ r, c }; hasS = 1; break;
                case 'E': t = T_EXIT; g->exit = (Pos){ r, c }; hasE = 1; break;
                default: goto fail;
            }
            setTile(&g->grid[r][c], t);
        }
    }
    fclose(f);
    if (!hasS || !hasE) return 0;
    /* the exit must always be reachable (doors count as openable) */
    return bfsPath(g, g->start, g->exit, 1, NULL) >= 0;
fail:
    fclose(f);
    return 0;
}

/* source: 0 = random maze, 1..3 = level file */
static void initGame(Game *g, Difficulty d, const char *name, int source) {
    const DiffCfg *cfg = &CFG[d];
    memset(g, 0, sizeof *g);
    g->diff = d;
    snprintf(g->name, sizeof g->name, "%s", name);

    int loaded = 0;
    if (source > 0) {
        loaded = loadLevelFile(g, source);
        if (!loaded) printf("Could not load level%d.txt - using a random maze instead.\n", source);
    }
    if (!loaded) {
        memset(g->grid, 0, sizeof g->grid);
        g->rows = cfg->rows;
        g->cols = cfg->cols;
        generateMaze(g);
        placeDoorAndKey(g);
        placeRandom(g, T_TRAP,   cfg->traps);
        placeRandom(g, T_HEALTH, cfg->packs);
        placeRandom(g, T_COIN,   cfg->coins);
    }
    g->player.pos    = g->start;
    g->player.health = START_HEALTH;
    g->fogOn         = (d == HARD);
    placeEnemies(g);
}

/* ============================ [M1] DRAWING =============================== */
static void drawBoard(const Game *g, const Pos *hint, int hintLen, const char *msg) {
    char mark[MAX_R][MAX_C];
    memset(mark, 0, sizeof mark);
    for (int i = 0; i < hintLen; i++) mark[hint[i].r][hint[i].c] = 1;

    int left = CFG[g->diff].timeLimit - elapsed(g);
    if (left < 0) left = 0;
    int hp = g->player.health < 0 ? 0 : g->player.health;
    int pr = g->player.pos.r, pc = g->player.pos.c;

    clearScreen();
    printf("=== MAZE ESCAPE | %s | %s ===\n", g->name, CFG[g->diff].name);
    printf("Health [");
    for (int i = 0; i < 10; i++) putchar(i < (hp + 9) / 10 ? '#' : '-');
    printf("] %3d   Score %d   Keys %d\n", hp, g->player.score, g->player.keys);
    printf("Time left %d:%02d   Moves %d   Fog %s\n\n",
           left / 60, left % 60, g->player.moves, g->fogOn ? "ON" : "OFF");

    for (int r = 0; r < g->rows; r++) {
        for (int c = 0; c < g->cols; c++) {
            int visible = !g->fogOn ||
                          (abs(r - pr) <= FOG_RADIUS && abs(c - pc) <= FOG_RADIUS);
            char ch;
            if (r == pr && c == pc)                     ch = '@';
            else if (visible && enemyAt(g, r, c) >= 0)  ch = 'X';
            else if (visible || mark[r][c]) {
                ch = tileChar(g->grid[r][c].type);
                if (ch == ' ' && mark[r][c]) ch = '*';
            } else                                      ch = '?';
            putchar(ch);
        }
        putchar('\n');
    }
    printf("\n@ you  X enemy  # wall  ^ trap  + health  $ coin  K key  D door  E exit  * hint\n");
    printf("W/A/S/D move | H hint (-%d pts) | F fog | P save | Q quit\n", HINT_COST);
    if (msg && msg[0]) printf("\n>> %s\n", msg);
}

/* ====================== [M3] HEALTH / SCORE helpers ====================== */
static void losePoints(Game *g, int pts) {
    g->player.score -= pts;
    if (g->player.score < 0) g->player.score = 0;
}

/* ===================== [M1] PLAYER MOVEMENT + TILE EFFECTS =============== */
/* Returns 1 if the move happened (a turn is used), 0 if it was rejected. */
static int tryMove(Game *g, int dr, int dc, char *msg) {
    Player *p = &g->player;
    int nr = p->pos.r + dr, nc = p->pos.c + dc;
    char buf[80];

    if (!inBounds(g, nr, nc))            { addMsg(msg, "You can't leave the map!"); return 0; }
    Cell *cell = &g->grid[nr][nc];
    if (cell->type == T_WALL)            { addMsg(msg, "Blocked: that's a wall!");  return 0; }
    if (cell->type == T_DOOR) {
        if (p->keys <= 0)                { addMsg(msg, "The door is locked. Find the key (K)!"); return 0; }
        p->keys--;
        setTile(cell, T_FLOOR);
        addMsg(msg, "You unlocked the door!");
    }

    p->pos = (Pos){ nr, nc };
    p->moves++;

    switch (cell->type) {                 /* union member chosen by the type */
        case T_TRAP:
            p->health -= cell->fx.trap_damage;
            losePoints(g, 5);
            snprintf(buf, sizeof buf, "Trap! -%d health", cell->fx.trap_damage);
            addMsg(msg, buf);
            break;
        case T_HEALTH:
            p->health += cell->fx.health_bonus;
            if (p->health > START_HEALTH) p->health = START_HEALTH;
            snprintf(buf, sizeof buf, "Health pack! +%d health", cell->fx.health_bonus);
            addMsg(msg, buf);
            setTile(cell, T_FLOOR);
            break;
        case T_COIN:
            p->score += cell->fx.coin_value;
            snprintf(buf, sizeof buf, "Coin! +%d points", cell->fx.coin_value);
            addMsg(msg, buf);
            setTile(cell, T_FLOOR);
            break;
        case T_KEY:
            p->keys++;
            addMsg(msg, "You picked up a key!");
            setTile(cell, T_FLOOR);
            break;
        default: break;
    }
    return 1;
}

/* ================= [M2] ENEMIES + COLLISION DETECTION ==================== */
static void relocateEnemy(Game *g, int i) {
    for (int tries = 0; tries < 500; tries++) {
        int r = rand() % g->rows, c = rand() % g->cols;
        if (g->grid[r][c].type == T_FLOOR && enemyAt(g, r, c) < 0 &&
            abs(r - g->player.pos.r) + abs(c - g->player.pos.c) >= 8) {
            g->enemies[i].pos = (Pos){ r, c };
            return;
        }
    }
}

static void checkCollisions(Game *g, char *msg) {
    char buf[80];
    int dmg = CFG[g->diff].damage;
    for (int i = 0; i < g->enemyCount; i++) {
        if (samePos(g->enemies[i].pos, g->player.pos)) {
            g->player.health -= dmg;
            losePoints(g, 5);
            snprintf(buf, sizeof buf, "An enemy caught you! -%d health", dmg);
            addMsg(msg, buf);
            relocateEnemy(g, i);          /* enemy retreats so it can't chain-hit */
        }
    }
}

static void moveEnemies(Game *g, char *msg) {
    for (int i = 0; i < g->enemyCount; i++) {
        Enemy *e = &g->enemies[i];
        int handled = 0;

        if (e->type == CHASE) {           /* BFS shortest path to the player */
            Pos path[MAX_PATH];
            int len = bfsPath(g, e->pos, g->player.pos, 0, path);
            if (len > 0 && len <= CFG[g->diff].range) {
                handled = 1;
                if (enemyAt(g, path[0].r, path[0].c) < 0) e->pos = path[0];
            }
        }
        if (!handled) {                   /* patrol: random legal step */
            int first = rand() % 4;
            for (int k = 0; k < 4; k++) {
                int d = (first + k) % 4;
                int nr = e->pos.r + DR[d], nc = e->pos.c + DC[d];
                if (passable(g, nr, nc, 0) && enemyAt(g, nr, nc) < 0) {
                    e->pos = (Pos){ nr, nc };
                    break;
                }
            }
        }
    }
    checkCollisions(g, msg);
}

/* Hint: BFS route to the exit; if the door still blocks it, route to the key. */
static int computeHint(Game *g, Pos *hint, char *msg) {
    char buf[100];
    int len = bfsPath(g, g->player.pos, g->exit, g->player.keys > 0, hint);
    int toKey = 0;
    if (len < 0) {
        for (int r = 0; r < g->rows && len < 0; r++)
            for (int c = 0; c < g->cols && len < 0; c++)
                if (g->grid[r][c].type == T_KEY)
                    len = bfsPath(g, g->player.pos, (Pos){ r, c }, 0, hint), toKey = 1;
    }
    if (len <= 0) { addMsg(msg, "No hint available right now."); return 0; }
    losePoints(g, HINT_COST);
    g->hintsUsed++;
    snprintf(buf, sizeof buf, "Hint: %d steps to the %s (-%d pts)",
             len, toKey ? "KEY (the door blocks the exit)" : "exit", HINT_COST);
    addMsg(msg, buf);
    return len;
}

/* ========================= [M3] SAVE / LOAD ============================== */
static int saveGame(Game *g) {
    FILE *f = fopen(SAVE_FILE, "wb");
    if (!f) return 0;
    unsigned magic = SAVE_MAGIC;
    g->elapsedBase = elapsed(g);          /* fold elapsed time into the save */
    g->startTime = time(NULL);
    int ok = fwrite(&magic, sizeof magic, 1, f) == 1 &&
             fwrite(g, sizeof *g, 1, f) == 1;
    fclose(f);
    return ok;
}

static int loadGame(Game *g) {
    FILE *f = fopen(SAVE_FILE, "rb");
    if (!f) return 0;
    unsigned magic = 0;
    int ok = fread(&magic, sizeof magic, 1, f) == 1 && magic == SAVE_MAGIC &&
             fread(g, sizeof *g, 1, f) == 1;
    fclose(f);
    if (!ok) return 0;
    /* sanity checks so a damaged file cannot crash the game */
    if (g->rows < MIN_SIZE || g->rows > MAX_R || g->cols < MIN_SIZE || g->cols > MAX_C) return 0;
    if (g->diff < EASY || g->diff > HARD) return 0;
    if (g->enemyCount < 0 || g->enemyCount > MAX_ENEMIES) return 0;
    if (!inBounds(g, g->player.pos.r, g->player.pos.c)) return 0;
    for (int i = 0; i < g->enemyCount; i++)
        if (!inBounds(g, g->enemies[i].pos.r, g->enemies[i].pos.c)) return 0;
    g->name[sizeof g->name - 1] = '\0';
    g->startTime = time(NULL);
    return 1;
}

/* ========================= [M3] LEADERBOARD ============================== */
typedef struct { char name[24]; int score, time, diff; } Entry;

static int lbLoad(Entry e[]) {
    FILE *f = fopen(BOARD_FILE, "r");
    int n = 0;
    if (!f) return 0;
    while (n < TOP_N && fscanf(f, "%23s %d %d %d",
                               e[n].name, &e[n].score, &e[n].time, &e[n].diff) == 4)
        n++;
    fclose(f);
    return n;
}

/* Insert, keep sorted (score desc, then faster time), keep top 10.
 * Returns the new entry's rank (1-based) or 0 if it did not make the list. */
static int lbAdd(const char *name, int score, int secs, int diff) {
    Entry list[TOP_N + 1];
    int n = lbLoad(list);
    Entry now;
    snprintf(now.name, sizeof now.name, "%s", name);
    now.score = score; now.time = secs; now.diff = diff;

    int pos = n;                                   /* insertion sort step */
    while (pos > 0 && (list[pos - 1].score < now.score ||
          (list[pos - 1].score == now.score && list[pos - 1].time > now.time))) {
        list[pos] = list[pos - 1];
        pos--;
    }
    list[pos] = now;
    n++;
    if (n > TOP_N) n = TOP_N;

    FILE *f = fopen(BOARD_FILE, "w");
    if (f) {
        for (int i = 0; i < n; i++)
            fprintf(f, "%s %d %d %d\n", list[i].name, list[i].score, list[i].time, list[i].diff);
        fclose(f);
    }
    return pos < TOP_N ? pos + 1 : 0;
}

static void lbShow(void) {
    Entry list[TOP_N];
    int n = lbLoad(list);
    printf("\n=========== TOP 10 LEADERBOARD ===========\n");
    printf(" #  %-20s %6s %6s  %s\n", "Name", "Score", "Time", "Level");
    if (n == 0) printf("   (no scores yet - be the first!)\n");
    for (int i = 0; i < n; i++)
        printf("%2d  %-20s %6d %4ds  %s\n", i + 1, list[i].name, list[i].score,
               list[i].time, CFG[list[i].diff >= 0 && list[i].diff <= 2 ? list[i].diff : 0].name);
    printf("==========================================\n");
}

/* ============================ [M3] GAME LOOP ============================= */
static GameState play(Game *g) {
    GameState st = PLAYING;
    char msg[200] = "Reach the exit (E) before the time or your health runs out!";
    char line[64];
    Pos hint[MAX_PATH];
    int hintLen = 0;
    const DiffCfg *cfg = &CFG[g->diff];

    g->startTime = time(NULL);

    while (st == PLAYING) {
        drawBoard(g, hint, hintLen, msg);
        msg[0] = '\0';
        hintLen = 0;
        printf("Command > ");
        if (!readLine(line, sizeof line)) return QUIT;

        char key = (char)toupper((unsigned char)line[0]);
        int dr = 0, dc = 0, isMove = 0;
        switch (key) {
            case 'W': dr = -1; isMove = 1; break;
            case 'S': dr =  1; isMove = 1; break;
            case 'A': dc = -1; isMove = 1; break;
            case 'D': dc =  1; isMove = 1; break;
            case 'H': hintLen = computeHint(g, hint, msg); break;
            case 'F':
                g->fogOn = !g->fogOn;
                addMsg(msg, g->fogOn ? "Fog of war ON" : "Fog of war OFF");
                break;
            case 'P':
                addMsg(msg, saveGame(g) ? "Game saved!" : "Save failed (cannot write file).");
                break;
            case 'Q': {
                char ans[16];
                printf("Save before quitting? (y/n) ");
                if (readLine(ans, sizeof ans) && tolower((unsigned char)ans[0]) == 'y')
                    printf(saveGame(g) ? "Saved.\n" : "Save failed.\n");
                return QUIT;
            }
            default:
                if (key == '\0') addMsg(msg, "Invalid key: empty input. Use W/A/S/D.");
                else {
                    char buf[60];
                    snprintf(buf, sizeof buf, "Invalid key '%c'. Use W/A/S/D, H, F, P or Q.", key);
                    addMsg(msg, buf);
                }
        }

        if (isMove && tryMove(g, dr, dc, msg)) {
            checkCollisions(g, msg);                       /* walked into enemy */
            if (g->player.moves % cfg->speed == 0) moveEnemies(g, msg);
        }

        if (g->player.health <= 0)                       st = DEAD;
        else if (samePos(g->player.pos, g->exit))        st = WON;
        else if (elapsed(g) >= cfg->timeLimit)           st = TIMEOUT;
    }
    drawBoard(g, NULL, 0, "");
    return st;
}

static void finishGame(Game *g, GameState st) {
    const DiffCfg *cfg = &CFG[g->diff];
    int secs = elapsed(g);
    if (g->player.health < 0) g->player.health = 0;

    if (st == WON) {
        int left = cfg->timeLimit - secs;
        if (left < 0) left = 0;
        int bonus = left * 2;                      /* time bonus on escape */
        g->player.score += bonus;
        printf("\n*** YOU ESCAPED! ***\n");
        printf("Time bonus +%d  ->  FINAL SCORE %d  (time %ds, %d hints used)\n",
               bonus, g->player.score, secs, g->hintsUsed);
        int rank = lbAdd(g->name, g->player.score, secs, g->diff);
        if (rank) printf("You are #%d on the leaderboard!\n", rank);
        else      printf("Not in the top %d this time.\n", TOP_N);
        lbShow();
    } else if (st == DEAD) {
        printf("\nGAME OVER - you ran out of health. Score %d\n", g->player.score);
    } else if (st == TIMEOUT) {
        printf("\nGAME OVER - time is up! Score %d\n", g->player.score);
    }
    waitEnter();
}

/* ================================ main =================================== */
int main(void) {
    static Game game;                      /* static: large struct off the stack */
    srand((unsigned)time(NULL));

    for (;;) {
        printf("\n==============================\n");
        printf("   INTELLIGENT MAZE ESCAPE\n");
        printf("==============================\n");
        printf(" 1) New game\n 2) Load saved game\n 3) Leaderboard\n 4) How to play\n 5) Exit\n");
        int choice = readInt("Choose: ", 1, 5);
        if (choice == -1 || choice == 5) break;

        if (choice == 1) {
            char name[32];
            printf("Player name: ");
            if (!readLine(name, sizeof name)) break;
            name[20] = '\0';
            for (char *p = name; *p; p++) if (*p == ' ') *p = '_';
            if (name[0] == '\0') strcpy(name, "Player");

            int d = readInt("Difficulty: 1) Easy  2) Medium  3) Hard : ", 1, 3);
            if (d == -1) break;
            int s = readInt("Maze: 1) Random  2) Level 1  3) Level 2  4) Level 3 : ", 1, 4);
            if (s == -1) break;
            initGame(&game, (Difficulty)(d - 1), name, s - 1);
            finishGame(&game, play(&game));
        } else if (choice == 2) {
            if (loadGame(&game)) {
                printf("Loaded %s's game.\n", game.name);
                finishGame(&game, play(&game));
            } else {
                printf("No valid saved game found.\n");
                waitEnter();
            }
        } else if (choice == 3) {
            lbShow();
            waitEnter();
        } else if (choice == 4) {
            printf("\nReach the exit (E) before your health or the clock hits zero.\n"
                   "Type a command and press Enter. Enemies (X) chase you using BFS;\n"
                   "traps (^) hurt, coins ($) score, + heals, K opens the D door.\n"
                   "H shows the shortest path (costs points), F toggles fog of war.\n");
            waitEnter();
        }
    }
    printf("Goodbye!\n");
    return 0;
}