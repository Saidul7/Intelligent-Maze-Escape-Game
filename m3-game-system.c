/* ============================================================================
 * m3_game_system.c  -  MEMBER 3
 * Health / score / timer, difficulty table, save-load, leaderboard,
 * menus, game loop and integration (main).
 * ========================================================================== */
#include "maze.h"

/* Difficulty table: size, enemy count, enemy speed (enemy moves once every
 * `speed` player moves), time limit, damage, chase range, item counts. */
const DiffCfg CFG[3] = {
    /* name      rows cols en spd time dmg rng trap pack coin */
    { "Easy",    15,  15,  1, 4, 300, 10,  8,  6,   5,  12 },
    { "Medium",  21,  25,  3, 3, 240, 15, 12, 14,   6,  20 },
    { "Hard",    25,  35,  5, 2, 200, 20, 18, 26,   7,  28 }
};

/* ============================ small utilities ============================ */
static int readLine(char *buf, int size)
{
    if (!fgets(buf, size, stdin)) return 0;
    buf[strcspn(buf, "\r\n")] = '\0';
    return 1;
}

static int readInt(const char *prompt, int lo, int hi)
{
    char buf[64];
    int v;
    for (;;) {
        printf("%s", prompt);
        if (!readLine(buf, sizeof buf)) return -1;            /* EOF */
        if (sscanf(buf, "%d", &v) == 1 && v >= lo && v <= hi) return v;
        printf("  Please enter a number from %d to %d.\n", lo, hi);
    }
}

static void waitEnter(void)
{
    char buf[8];
    printf("Press Enter to continue...");
    readLine(buf, sizeof buf);
}

/* Append a message to the status line (used by all three members). */
void addMsg(char *msg, const char *text)
{
    size_t used = strlen(msg);
    if (used > 0 && used + 4 < 190) strcat(msg, " | ");
    strncat(msg, text, 190 - strlen(msg));
}

/* Seconds played so far (saved time + this session). */
int elapsed(const Game *g)
{
    return g->elapsedBase + (int)difftime(time(NULL), g->startTime);
}

/* ====================== HEALTH / SCORE helpers ========================== */
void losePoints(Game *g, int pts)
{
    g->player.score -= pts;
    if (g->player.score < 0) g->player.score = 0;
}

/* ============================== SAVE / LOAD ============================== */
static int saveGame(Game *g)
{
    FILE *f = fopen(SAVE_FILE, "wb");
    if (!f) return 0;

    unsigned magic = SAVE_MAGIC;
    g->elapsedBase = elapsed(g);              /* fold elapsed time into the save */
    g->startTime = time(NULL);

    int ok = fwrite(&magic, sizeof magic, 1, f) == 1 &&
             fwrite(g, sizeof *g, 1, f) == 1;
    fclose(f);
    return ok;
}

static int loadGame(Game *g)
{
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

/* ============================== LEADERBOARD ============================== */
typedef struct { char name[24]; int score, time, diff; } Entry;

static int lbLoad(Entry e[])
{
    FILE *f = fopen(BOARD_FILE, "r");
    int n = 0;
    if (!f) return 0;
    while (n < TOP_N &&
           fscanf(f, "%23s %d %d %d", e[n].name, &e[n].score, &e[n].time, &e[n].diff) == 4)
        n++;
    fclose(f);
    return n;
}

/* Insert, keep sorted (score desc, then faster time), keep top 10.
 * Returns the new entry's rank (1-based) or 0 if it did not make the list. */
static int lbAdd(const char *name, int score, int secs, int diff)
{
    Entry list[TOP_N + 1];
    int n = lbLoad(list);
    Entry now;

    snprintf(now.name, sizeof now.name, "%s", name);
    now.score = score;
    now.time = secs;
    now.diff = diff;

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

static void lbShow(void)
{
    Entry list[TOP_N];
    int n = lbLoad(list);

    printf("\n=========== TOP 10 LEADERBOARD ===========\n");
    printf(" #  %-20s %6s %6s  %s\n", "Name", "Score", "Time", "Level");
    if (n == 0) printf("  (no scores yet - be the first!)\n");
    for (int i = 0; i < n; i++)
        printf("%2d  %-20s %6d %4ds  %s\n", i + 1, list[i].name, list[i].score,
               list[i].time, CFG[list[i].diff >= 0 && list[i].diff <= 2 ? list[i].diff : 0].name);
    printf("==========================================\n");
}

/* ================================ GAME LOOP ============================== */
static GameState play(Game *g)
{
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
                if (key == '\0')
                    addMsg(msg, "Invalid key: empty input. Use W/A/S/D.");
                else {
                    char buf[60];
                    snprintf(buf, sizeof buf, "Invalid key '%c'. Use W/A/S/D, H, F, P or Q.", key);
                    addMsg(msg, buf);
                }
        }

        if (isMove && tryMove(g, dr, dc, msg)) {
            checkCollisions(g, msg);                       /* walked into enemy */
            if (g->player.moves % cfg->speed == 0)
                moveEnemies(g, msg);
        }

        if (g->player.health <= 0)                       st = DEAD;
        else if (samePos(g->player.pos, g->exit))        st = WON;
        else if (elapsed(g) >= cfg->timeLimit)           st = TIMEOUT;
    }
    drawBoard(g, NULL, 0, "");
    return st;
}

static void finishGame(Game *g, GameState st)
{
    const DiffCfg *cfg = &CFG[g->diff];
    int secs = elapsed(g);
    if (g->player.health < 0) g->player.health = 0;

    if (st == WON) {
        int left = cfg->timeLimit - secs;
        if (left < 0) left = 0;
        int bonus = left * 2;                             /* time bonus on escape */
        g->player.score += bonus;
        printf("\n*** YOU ESCAPED! ***\n");
        printf("Time bonus +%d -> FINAL SCORE %d (time %ds, %d hints used)\n",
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

/* ================================== main ================================= */
int main(void)
{
    static Game game;                         /* static: large struct off the stack */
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
            for (char *p = name; *p; p++)
                if (*p == ' ') *p = '_';
            if (name[0] == '\0') strcpy(name, "Player");

            int d = readInt("Difficulty: 1) Easy 2) Medium 3) Hard : ", 1, 3);
            if (d == -1) break;
            int s = readInt("Maze: 1) Random 2) Level 1 3) Level 2 4) Level 3 : ", 1, 4);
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
