// Cyberpunk 2077's hooks into AstraPassthrough.fx (see the list at the top of that file), shipped beside it in place of
// the foundation's empty ones.
// With the low sun full on her, her skin and her white jacket were shown plain white and glowed in the game's bloom. The
// likely cause is the one The Witcher 3 had: a straight fit of a curve steep at its top asks the game for many times the
// light her white needs.
#define ASTRA_TONE_BEND true
