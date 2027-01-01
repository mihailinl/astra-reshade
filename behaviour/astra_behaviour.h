/* astra_behaviour.h - how Astra goes along with a player, as one library for every game: what she wants, when, and what has
 * to be asked about the world first. The game (its runner) reads the player, answers the questions, moves her its own way
 * and says how far she got. Plain C, metres, degrees and seconds; x and y on the ground, z up, right-handed (yaw 0 is +x,
 * 90 is +y).
 *
 * One frame:
 *   n = astra_behaviour_ask(b, &facts, q, most)   what has to be known first; 0: nothing (more)
 *   astra_behaviour_answer(b, a, n)               ...in any order, as many as there are; then ask again
 *   astra_behaviour_think(b, &want)               the step she wants
 *   astra_behaviour_moved(b, &went, &her)         where it took her: past the walls, on the ground
 * A game that cannot answer at once calls think and moved all the same, answers some frames later and asks again: till all
 * the answers are in she lives by the last ones, and she appears nowhere it has not answered about (half a second is the
 * most she waits). Answers a second late are asked for anew. `most`: how many questions the game takes at a time, 32 at
 * most. An answer of -1: not looked yet, ask again. */
#ifndef ASTRA_BEHAVIOUR_H
#define ASTRA_BEHAVIOUR_H
#include <stdint.h>

#ifdef _WIN32
#define ASTRA_BEHAVIOUR_API __declspec(dllexport)
#else
#define ASTRA_BEHAVIOUR_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ASTRA_BEHAVIOUR_VERSION 2

typedef struct astra_behaviour astra_behaviour;

/* The game's own numbers, once (0: the usual one). */
typedef struct
{
	double keep, follow_start, roam_radius, top_speed, run_off, calm, jog, over;
	double teleport; /* further off than this she is put beside the player */
	double behind, aside; /* where she appears: this far behind the player (negative: ahead), this far aside */
	uint32_t spot_every_ms, way_every_ms;
	uint32_t chance; /* seeds her chances; 0: the usual */
	uint32_t waits;  /* 1: the first time she comes she waits for room for her and for a floor under the player (15 to 20 s at
	                    most), and where there is no room she is put where the player is, never in a wall */
} astra_behaviour_game;

typedef struct
{
	double dt, clock; /* s; the clock never stands or goes back */
	double x, y, z, yaw; /* the player: feet, where they look */
	double ground;       /* the height under her; NaN: not known */
	double size;         /* as the player set it, 1: usual */
	double own_size;     /* her usual size in this game */
	int32_t seen;        /* she is on the screen */
	int32_t off_ground;  /* the player jumps, falls or climbs: how high they are says nothing of a floor yet */
	/* What a game may know besides; all 0: it does not. */
	int32_t has_map;  /* it finds ways by a map of its own: answers ASTRA_ASK_PATH */
	int32_t floorless; /* no floor is under the player */
	int32_t held;     /* 1: it has something for her to do on her way (a door to open): she goes to (hold_x, hold_y), stands
	                     there and is not stuck. 2: round what the game sees on her way: by (hold_x, hold_y), and on */
	int32_t barred;   /* ...and she does not get through there: after 2 s she is put beside the player, a stroll ends */
	double hold_x, hold_y;
	/* What she stands on has moved her since the last frame (a ship, a lift): by (floor_x, floor_y, floor_z), and turned
	   her by floor_yaw. She is taken along here: `want` and `her` are where that took her. */
	int32_t carried;  /* 0: no, 1: her, 2: the player too, who stands on the same */
	int32_t pad;
	double floor_x, floor_y, floor_z, floor_yaw;
} astra_behaviour_facts;

enum
{
	ASTRA_ASK_KNOWN = 1, /* the game's map of ways knows (x, y, z): 0, 1 */
	ASTRA_ASK_FREE = 2,  /* she could stand at (x, y, z): 0, 1 */
	ASTRA_ASK_IN = 3,    /* what she stands in at (x, y, z): 0 nothing, 1 a body, 2 a wall */
	ASTRA_ASK_CLEAR = 4, /* she could walk straight from (x, y, z) to (to_x, to_y, to_z): 0, 1 */
	ASTRA_ASK_PATH = 5,  /* the way from (x, y, z) to (to_x, to_y, to_z) by the game's map, only with has_map: 0 there is none
	                        (she looks for one herself), 1 straight, 2 it bends: by way of (x, y) first, `left` in all */
};

typedef struct
{
	int32_t number, what;
	int32_t by_map, walks; /* KNOWN's answer for where the player is; IN: she walks, brushing past is not standing in it */
	double x, y, z, to_x, to_y, to_z;
} astra_behaviour_question;

typedef struct
{
	int32_t number, says;
	double x, y, left; /* PATH's 2: the next point on it, at least half a metre on, and how long the whole way is */
} astra_behaviour_answer_t;

typedef struct
{
	int32_t moves; /* 0: she stands, vanishes or was put: no step to take, but moved() all the same */
	int32_t put;   /* she is put at (x, y, z) this frame, a cut */
	double x, y, z; /* where she is before the step */
	double step_x, step_y;
} astra_behaviour_want;

typedef struct
{
	double x, y, z; /* where she is now */
} astra_behaviour_went;

typedef struct
{
	double x, y, z, yaw, vx, vy; /* where she is, the way she faces, her stride */
} astra_behaviour_stride;

typedef struct
{
	double x, y, z, yaw, vx, vy, speed;
	int32_t placed, mode; /* 0 stands, 1 comes along, 2 strolls */
	int32_t vanished, appeared, settled; /* how often so far: teleport_out, teleport_in, teleport_done */
	int32_t pad;
	double to_x, to_y; /* where she heads in a straight line: the next point of her way, or its end */
} astra_behaviour_her;

ASTRA_BEHAVIOUR_API int32_t astra_behaviour_version(void);
ASTRA_BEHAVIOUR_API astra_behaviour *astra_behaviour_new(const astra_behaviour_game *game);
ASTRA_BEHAVIOUR_API void astra_behaviour_free(astra_behaviour *b);
/* The game had her itself for a while (walked her, sat her down) and gives her back; also the first time, when it has put
 * her in the world itself. Before the frame's first ask. */
ASTRA_BEHAVIOUR_API void astra_behaviour_here(astra_behaviour *b, const astra_behaviour_stride *s);
/* She is not in the world any more (another level, or the player is suddenly far off): she comes as the first time, with no
 * puff where she was. Before the frame's first ask. */
ASTRA_BEHAVIOUR_API void astra_behaviour_gone(astra_behaviour *b);
ASTRA_BEHAVIOUR_API int32_t astra_behaviour_ask(astra_behaviour *b, const astra_behaviour_facts *facts, astra_behaviour_question *q, int32_t most);
ASTRA_BEHAVIOUR_API void astra_behaviour_answer(astra_behaviour *b, const astra_behaviour_answer_t *a, int32_t n);
ASTRA_BEHAVIOUR_API void astra_behaviour_think(astra_behaviour *b, astra_behaviour_want *want);
ASTRA_BEHAVIOUR_API void astra_behaviour_moved(astra_behaviour *b, const astra_behaviour_went *went, astra_behaviour_her *her);

#ifdef __cplusplus
}
#endif
#endif
