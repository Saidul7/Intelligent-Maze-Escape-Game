/* ============================================================================
 * m2_enemy_ai.c  -  MEMBER 2
 * BFS path-finding, enemy placement and movement, collision detection, hint.
 * ========================================================================== */
#include "maze.h"

static const int DR[4] = { -1, 1, 0, 0 };
static const int DC[4] = { 0, 0, -1, 1 };

/* ========================= BFS PATH-FINDING (array queue) ================ */
static int passable(const Game *g, int r, int c, int canOpenDoors)
{
    if (!inBounds(g, r, c)) return 0;
    Tile t = g->grid[r][c].type;
    if (t == T_WALL) return 0;
    if (t == T_DOOR && !canOpenDoors) return 0;
    return 1;
}

/* Breadth-first search from `from`. Fills dist[][] (-1 = unreachable) and
 * parent[][] so a shortest path can be rebuilt. The queue is a plain array
 * with head/tail indices - no library needed. */
void bfsCore(const Game *g, Pos from, int canOpen,
             int dist[MAX_R][MAX_C], Pos parent[MAX_R][MAX_C])
{
    Pos queue[MAX_PATH];
    int head = 0, tail = 0;

    for (int r = 0; r < MAX_R; r++)
        for (int c = 0; c < MAX_C; c++)
            dist[r][c] = -1;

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
int bfsPath(const Game *g, Pos from, Pos to, int canOpen, Pos *path)
{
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

/* ============================ ENEMY PLACEMENT ============================ */
/* Returns the index of the enemy standing on (r,c), or -1 if there is none. */
int enemyAt(const Game *g, int r, int c)
{
    for (int i = 0; i < g->enemyCount; i++)
        if (g->enemies[i].pos.r == r && g->enemies[i].pos.c == c)
            return i;
    return -1;
}

void placeEnemies(Game *g)
{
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

/* ===================== ENEMIES + COLLISION DETECTION ===================== */
static void relocateEnemy(Game *g, int i)
{
    for (int tries = 0; tries < 500; tries++) {
        int r = rand() % g->rows, c = rand() % g->cols;
        if (g->grid[r][c].type == T_FLOOR && enemyAt(g, r, c) < 0 &&
            abs(r - g->player.pos.r) + abs(c - g->player.pos.c) >= 8) {
            g->enemies[i].pos = (Pos){ r, c };
            return;
        }
    }
}

void checkCollisions(Game *g, char *msg)
{
    char buf[80];
    int dmg = CFG[g->diff].damage;

    for (int i = 0; i < g->enemyCount; i++) {
        if (samePos(g->enemies[i].pos, g->player.pos)) {
            g->player.health -= dmg;
            losePoints(g, 5);                       /* Member 3's helper */
            snprintf(buf, sizeof buf, "An enemy caught you! -%d health", dmg);
            addMsg(msg, buf);
            relocateEnemy(g, i);                    /* enemy retreats so it can't chain-hit */
        }
    }
}

void moveEnemies(Game *g, char *msg)
{
    for (int i = 0; i < g->enemyCount; i++) {
        Enemy *e = &g->enemies[i];
        int handled = 0;

        if (e->type == CHASE) {                     /* BFS shortest path to the player */
            Pos path[MAX_PATH];
            int len = bfsPath(g, e->pos, g->player.pos, 0, path);
            if (len > 0 && len <= CFG[g->diff].range) {
                handled = 1;
                if (enemyAt(g, path[0].r, path[0].c) < 0)
                    e->pos = path[0];
            }
        }
        if (!handled) {                             /* patrol: random legal step */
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

/* ================================= HINT ================================== */
/* Hint: BFS route to the exit; if the door still blocks it, route to the key. */
int computeHint(Game *g, Pos *hint, char *msg)
{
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
    snprintf(buf, sizeof buf, "Hint: %d steps to the %s (-%d pts)", len,
             toKey ? "KEY (the door blocks the exit)" : "exit", HINT_COST);
    addMsg(msg, buf);
    return len;
}
