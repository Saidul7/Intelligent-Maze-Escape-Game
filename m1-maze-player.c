/* ============================================================================
 * m1_maze_player.c  -  MEMBER 1
 * Maze generation, level loading, map drawing, player movement.
 * ========================================================================== */
#include "maze.h"

/* ============================ small map helpers ========================== */
static void clearScreen(void)
{
#ifdef _WIN32
    system("cls");
#else
    system("clear");
#endif
}

int inBounds(const Game *g, int r, int c)
{
    return r >= 0 && r < g->rows && c >= 0 && c < g->cols;
}

int samePos(Pos a, Pos b)
{
    return a.r == b.r && a.c == b.c;
}

/* Set a tile's type and fill the matching member of the union. */
void setTile(Cell *cell, Tile t)
{
    cell->type = t;
    cell->fx.coin_value = 0;
    switch (t) {
        case T_TRAP:   cell->fx.trap_damage = 10;  break;
        case T_HEALTH: cell->fx.health_bonus = 25; break;
        case T_COIN:   cell->fx.coin_value = 10;   break;
        default: break;
    }
}

static char tileChar(Tile t)
{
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

/* ================== MAZE GENERATION (DFS / backtracking) ================= */
static void generateMaze(Game *g)
{
    static const int sr[4] = { -2, 2, 0, 0 }, sc[4] = { 0, 0, -2, 2 };
    int n = g->rows, m = g->cols;
    Pos stack[MAX_PATH];
    int top = 0;

    for (int r = 0; r < n; r++)
        for (int c = 0; c < m; c++)
            setTile(&g->grid[r][c], T_WALL);

    setTile(&g->grid[1][1], T_FLOOR);
    stack[top++] = (Pos){ 1, 1 };

    while (top > 0) {                         /* explicit stack = backtracking */
        Pos cur = stack[top - 1];
        int opts[4], k = 0;

        for (int d = 0; d < 4; d++) {
            int nr = cur.r + sr[d], nc = cur.c + sc[d];
            if (nr > 0 && nr < n - 1 && nc > 0 && nc < m - 1 &&
                g->grid[nr][nc].type == T_WALL)
                opts[k++] = d;
        }
        if (k == 0) { top--; continue; }      /* dead end: backtrack */

        int d = opts[rand() % k];
        setTile(&g->grid[cur.r + sr[d] / 2][cur.c + sc[d] / 2], T_FLOOR);
        setTile(&g->grid[cur.r + sr[d]][cur.c + sc[d]], T_FLOOR);
        stack[top++] = (Pos){ cur.r + sr[d], cur.c + sc[d] };
    }

    /* Knock out a few inner walls so the maze has loops (more interesting
     * for chasing enemies). Walls between two floor cells only. */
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

static void placeRandom(Game *g, Tile t, int count)
{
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
static void placeDoorAndKey(Game *g)
{
    Pos path[MAX_PATH];
    int len = bfsPath(g, g->start, g->exit, 1, path);   /* BFS is Member 2's */
    if (len < 6) return;

    Pos d = path[len / 2];
    setTile(&g->grid[d.r][d.c], T_DOOR);

    int dist[MAX_R][MAX_C];
    Pos parent[MAX_R][MAX_C], cand[MAX_PATH];
    int k = 0;
    bfsCore(g, g->start, 0, dist, parent);              /* door treated as wall */
    for (int r = 0; r < g->rows; r++)
        for (int c = 0; c < g->cols; c++)
            if (dist[r][c] >= 3 && g->grid[r][c].type == T_FLOOR)
                cand[k++] = (Pos){ r, c };

    if (k == 0) { setTile(&g->grid[d.r][d.c], T_FLOOR); return; }
    Pos kp = cand[rand() % k];
    setTile(&g->grid[kp.r][kp.c], T_KEY);
}

/* ============================ LEVEL FILE LOADING ========================= */
/* Load a predefined level from level<N>.txt.
 * File format: first line "rows cols", then one text line per maze row.
 * # wall  . floor  S start  E exit  ^ trap  + health  $ coin  K key  D door */
static int loadLevelFile(Game *g, int level)
{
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
                case '#': t = T_WALL; break;
                case '.': case ' ': t = T_FLOOR; break;
                case '^': t = T_TRAP; break;
                case '+': t = T_HEALTH; break;
                case '$': t = T_COIN; break;
                case 'K': t = T_KEY; break;
                case 'D': t = T_DOOR; break;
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
void initGame(Game *g, Difficulty d, const char *name, int source)
{
    const DiffCfg *cfg = &CFG[d];

    memset(g, 0, sizeof *g);
    g->diff = d;
    snprintf(g->name, sizeof g->name, "%s", name);

    int loaded = 0;
    if (source > 0) {
        loaded = loadLevelFile(g, source);
        if (!loaded)
            printf("Could not load level%d.txt - using a random maze instead.\n", source);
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
    placeEnemies(g);                                    /* Member 2's function */
}

/* ================================ DRAWING ================================ */
void drawBoard(const Game *g, const Pos *hint, int hintLen, const char *msg)
{
    char mark[MAX_R][MAX_C];
    memset(mark, 0, sizeof mark);
    for (int i = 0; i < hintLen; i++)
        mark[hint[i].r][hint[i].c] = 1;

    int left = CFG[g->diff].timeLimit - elapsed(g);     /* elapsed() is Member 3's */
    if (left < 0) left = 0;
    int hp = g->player.health < 0 ? 0 : g->player.health;
    int pr = g->player.pos.r, pc = g->player.pos.c;

    clearScreen();
    printf("=== MAZE ESCAPE | %s | %s ===\n", g->name, CFG[g->diff].name);
    printf("Health [");
    for (int i = 0; i < 10; i++)
        putchar(i < (hp + 9) / 10 ? '#' : '-');
    printf("] %3d   Score %d   Keys %d\n", hp, g->player.score, g->player.keys);
    printf("Time left %d:%02d   Moves %d   Fog %s\n\n",
           left / 60, left % 60, g->player.moves, g->fogOn ? "ON" : "OFF");

    for (int r = 0; r < g->rows; r++) {
        for (int c = 0; c < g->cols; c++) {
            int visible = !g->fogOn ||
                          (abs(r - pr) <= FOG_RADIUS && abs(c - pc) <= FOG_RADIUS);
            char ch;
            if (r == pr && c == pc)                     ch = '@';
            else if (visible && enemyAt(g, r, c) >= 0)  ch = 'X';   /* Member 2's */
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

/* ===================== PLAYER MOVEMENT + TILE EFFECTS ==================== */
/* Returns 1 if the move happened (a turn is used), 0 if it was rejected. */
int tryMove(Game *g, int dr, int dc, char *msg)
{
    Player *p = &g->player;
    int nr = p->pos.r + dr, nc = p->pos.c + dc;
    char buf[80];

    if (!inBounds(g, nr, nc)) { addMsg(msg, "You can't leave the map!"); return 0; }

    Cell *cell = &g->grid[nr][nc];
    if (cell->type == T_WALL) { addMsg(msg, "Blocked: that's a wall!"); return 0; }

    if (cell->type == T_DOOR) {
        if (p->keys <= 0) { addMsg(msg, "The door is locked. Find the key (K)!"); return 0; }
        p->keys--;
        setTile(cell, T_FLOOR);
        addMsg(msg, "You unlocked the door!");
    }

    p->pos = (Pos){ nr, nc };
    p->moves++;

    switch (cell->type) {                     /* union member chosen by the type */
        case T_TRAP:
            p->health -= cell->fx.trap_damage;
            losePoints(g, 5);                 /* Member 3's helper */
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
