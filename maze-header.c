/* ============================================================================
 * maze.h - SHARED HEADER (all three members include this file)
 * CSE 0613 111L - Structured Programming Lab (Project 1)
 * Intelligent Maze Escape Game
 *
 * This file holds everything the three parts must agree on:
 * constants, enums, structs, and the list of functions that one part
 * lets the other parts use.
 * ========================================================================== */
#ifndef MAZE_H
#define MAZE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

/* ------------------------------ constants -------------------------------- */
#define MAX_R        41          /* largest supported maze (rows)    */
#define MAX_C        41          /* largest supported maze (columns) */
#define MIN_SIZE     15          /* spec: at least 15 x 15           */
#define MAX_ENEMIES  5           /* spec: 1-5 enemies                */
#define MAX_PATH     (MAX_R * MAX_C)
#define FOG_RADIUS   3
#define START_HEALTH 100
#define HINT_COST    10
#define TOP_N        10
#define SAVE_FILE    "savegame.dat"
#define BOARD_FILE   "leaderboard.txt"
#define SAVE_MAGIC   0x4D415A32u /* "MAZ2": detects wrong / corrupt files */

/* -------------------------------- enums ---------------------------------- */
typedef enum { T_FLOOR, T_WALL, T_TRAP, T_HEALTH, T_COIN, T_KEY, T_DOOR, T_EXIT } Tile;
typedef enum { EASY, MEDIUM, HARD } Difficulty;
typedef enum { PLAYING, WON, DEAD, TIMEOUT, QUIT } GameState;
typedef enum { PATROL, CHASE } EnemyType;

/* ------------------------- union: tile effects --------------------------- */
/* A tile only ever needs ONE number, and what it means depends on the tile's
 * type. A union stores all three meanings in the memory of a single int. */
union TileEffect {
    int trap_damage;   /* used when type == T_TRAP   */
    int health_bonus;  /* used when type == T_HEALTH */
    int coin_value;    /* used when type == T_COIN   */
};

/* ------------------------------ structures ------------------------------- */
typedef struct { Tile type; union TileEffect fx; } Cell;

typedef struct { int r, c; } Pos;
typedef struct { Pos pos; int health, score, keys, moves; } Player;
typedef struct { Pos pos; EnemyType type; } Enemy;

typedef struct {
    Cell grid[MAX_R][MAX_C];       /* 2-D array of structs */
    int rows, cols;
    Player player;
    Enemy enemies[MAX_ENEMIES];
    int enemyCount;
    Pos start, exit;
    Difficulty diff;
    int elapsedBase;               /* seconds already played (save) */
    time_t startTime;              /* when this session started     */
    int fogOn;
    int hintsUsed;
    char name[24];
} Game;                            /* no pointers inside, so 1 fwrite saves it */

typedef struct {
    const char *name;
    int rows, cols, enemies, speed, timeLimit, damage, range, traps, packs, coins;
} DiffCfg;

/* Difficulty table (defined in m3_game_system.c) */
extern const DiffCfg CFG[3];

/* ===========================================================================
 * FUNCTIONS SHARED BETWEEN MEMBERS
 * ======================================================================== */

/* ---- Member 1 : m1_maze_player.c ---------------------------------------- */
int  inBounds(const Game *g, int r, int c);
int  samePos(Pos a, Pos b);
void setTile(Cell *cell, Tile t);
void initGame(Game *g, Difficulty d, const char *name, int source);
void drawBoard(const Game *g, const Pos *hint, int hintLen, const char *msg);
int  tryMove(Game *g, int dr, int dc, char *msg);

/* ---- Member 2 : m2_enemy_ai.c ------------------------------------------- */
void bfsCore(const Game *g, Pos from, int canOpen,
             int dist[MAX_R][MAX_C], Pos parent[MAX_R][MAX_C]);
int  bfsPath(const Game *g, Pos from, Pos to, int canOpen, Pos *path);
int  enemyAt(const Game *g, int r, int c);
void placeEnemies(Game *g);
void checkCollisions(Game *g, char *msg);
void moveEnemies(Game *g, char *msg);
int  computeHint(Game *g, Pos *hint, char *msg);

/* ---- Member 3 : m3_game_system.c ---------------------------------------- */
void addMsg(char *msg, const char *text);
int  elapsed(const Game *g);
void losePoints(Game *g, int pts);

#endif /* MAZE_H */
