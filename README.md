# Intelligent-Maze-Escape-Game
Developed a console game in which a player (@) must escape a maze from the start cell to the exit cell before time or health runs out, while avoiding enemies and obstacles. Required programming concepts: 2D arrays, struct (Player, Enemy, Game), enums, pointers for passing game state, array-based queue for BFS, rand()/srand(),time.h, loops/conditionals, binary or text file I/O; a union may represent tile effects (trap damage / health bonus / coin value).
# Detailed Function Requirements
Maze: A random N × M maze (e.g., randomized DFS/backtracking) or load at least three predefined level files.
The exit is always reachable. Included walls, traps, health packs and coins.
Player: Move with W/A/S/D. Reject moves into walls or outside the map and display a message. Track moves, health,
score and remaining time.
Enemies: 1–5 enemies depending on difficulty. They patrol randomly or chase the player using BFS shortest path. Collision
with an enemy or trap reduces health.
Game rules: Points for coins, time bonus on escape, penalties for hits. The game ends on escape, zero health or timeout.
Difficulty: Easy/Medium/Hard change maze size, enemy count/speed, time limit and damage.
Persistence: save/load the full game state (map, positions, health, score, time) and maintain a sorted top-10 leaderboard
in a file.
# Advanced Features
Fog-of-war visibility, keys and doors, power-ups, hint using shortest path, multiple enemy behaviours, replay of the best run.
