#pragma once
// Her picture in the game's: the engine's frames (shared memory, "MCPT": premultiplied colour + linear depth,
// crop-aware) are uploaded into AstraPassthrough.fx's textures; the effect re-projects the picture from the
// camera it was drawn with onto the camera being presented, and depth-tests it against the game's depth.
#include "view.h"
#include <cstdint>

namespace reshade::api
{
	struct effect_runtime;
	struct command_list;
	struct command_queue;
	struct swapchain;
}

namespace layer
{
	/// From DllMain: subscribes to ReShade's effect events.
	void install();
	/// Composite her this frame (the engine is linked, a provider is live and she is shown).
	void set_active(bool active);
	bool active();
	/// The effects about to run draw into the game's HDR scene colour, before its tonemapper (pretone.cpp), on a game
	/// thread recording command list `frame` presents in: her picture is mapped into the scene's light (tone.h), the
	/// game's own grade applies to her after, and her picture is uploaded through that command list.
	/// `frame`: the present it belongs to (pretone's count; set at every present too) - the clock of the staging ring
	/// her planes are uploaded from. `vp_w`/`vp_h` (hdr only): the tonemapper's viewport - her copy's size - so the
	/// depth uv scale (frame_meta's, for a game whose depth buffer is on a padded grid too) can be measured fresh
	/// every run, against whatever size ReShade's own depth add-on actually picked. `input` (hdr only): the scene colour is
	/// the game's upscaler's input (pretone's Path=upscaler) - frame_meta::kInput.
	void set_hdr_pass(bool hdr, unsigned long long frame, uint32_t vp_w = 0, uint32_t vp_h = 0, bool input = false);
	/// At each present, before its effects: the picture already holds her (a frame the game generated out of ones her pass
	/// was drawn into: pretone_rules::in_picture) - she is not drawn over it a second time.
	void set_in_picture(bool held);
	/// Her passes into the upscaler's input that the game's tone curve was measured at, so far.
	unsigned long long tone_pairs();
	/// On the present thread, in ReShade's Present, with no pass on a recording thread: the textures such a pass found
	/// missing are made and bound (a binding on its thread would wait for a lock Present holds, and Present for the pass).
	void present_work(reshade::api::effect_runtime *runtime);
	/// Whether present_work has something to bind at this Present: ReShade waits for the GPU there, so it takes a while.
	bool present_work_due();
	/// Whether it is binding now, on the present thread. Read by a pass that met this Present.
	bool binding();
	/// What present_work bound since the last call: how often, in how many bindings, why, and the longest time it took.
	struct PresentBinds
	{
		unsigned times = 0, bindings = 0, picture = 0, sun = 0, other = 0;
		double worst_ms = 0.0;
	};
	PresentBinds present_binds();
	/// On the present thread: this Present goes on over a pass that did not end (pretone::present_begins). What `layer`
	/// keeps is that pass's: until the next call with false, nothing here is touched on this thread.
	void set_present_over_pass(bool over);
	/// Her pass into the upscaler's input, right before set_hdr_pass(true, ..., input): the depth the game hands its upscaler
	/// (`depth`, a D3D12 resource in `state` - D3D12_RESOURCE_STATES; its image w x h at the corner, 0: all of it) copied
	/// through `cmd` into the effect's own texture (ASTRAINPUTDEPTH), in step with the pass - never bound in its place: a
	/// binding is written on the CPU at once, while the pass is executed when the GPU gets to the game's command list.
	/// false (nothing copied - none tagged, its state unknown, not Direct3D 12): the effect tests her against ReShade's
	/// depth add-on's pick. Cleared at set_hdr_pass(false).
	bool copy_input_depth(reshade::api::effect_runtime *runtime, reshade::api::command_list *cmd, uint64_t depth, uint32_t state, uint32_t w, uint32_t h);
	/// The same for the motion vectors the game hands its upscaler (ASTRAINPUTMV): the effect keeps them where she is not
	/// and writes hers where she is (AstraMotion_<w>_<h>), and write_input_mv copies that back into the game's.
	bool copy_input_mv(reshade::api::effect_runtime *runtime, reshade::api::command_list *cmd, uint64_t mv, uint32_t state, uint32_t w, uint32_t h);
	/// After her pass into the upscaler's input ran (its effects' size vp_w x vp_h): the motion vectors it made copied into
	/// the game's, through `cmd`, before the upscaler reads them - when copy_input_mv copied them for this pass, the frame's
	/// matrices were known and the effect's HerMotion is on. False: the game's are left as they are.
	bool write_input_mv(reshade::api::effect_runtime *runtime, reshade::api::command_list *cmd, uint32_t vp_w, uint32_t vp_h);
	/// Her pass before the tonemapper, right before set_hdr_pass(true, ...): the game's bloom (`bloom`, in `state` - a
	/// D3D12_RESOURCE_STATES; ignored on D3D11), its image w x h at the corner, `div` scene pixels per texel, copied through
	/// `cmd` for the effect (ASTRABLOOM) - the tonemapper adds it over her, so a bright thing behind her glowed through her.
	/// False: not this pass (no format the effect writes back, or the effect compiles once more for a new size or format).
	bool bloom_in(reshade::api::effect_runtime *runtime, reshade::api::command_list *cmd, uint64_t bloom, uint32_t state, uint32_t w, uint32_t h,
		uint32_t div);
	/// After that pass ran (its effects' size vp_w x vp_h): the effect's dimmed bloom copied back into the game's, through
	/// `cmd`, before the tonemapper reads it. False: the game's is left as it is.
	bool bloom_out(reshade::api::effect_runtime *runtime, reshade::api::command_list *cmd, uint32_t vp_w, uint32_t vp_h);
	/// How many times bloom_out wrote the game's bloom (pretone's 30-s line).
	unsigned long long bloom_writes();
	/// At every Present (after pretone::present_begins: no pass of hers is recorded meanwhile), before ReShade's own work
	/// there: when a pass into the upscaler's input ran this frame, the picture the game presents is copied (ASTRASHOWN)
	/// through the queue's immediate command list - the next such pass pairs it with the scene colour this one sampled,
	/// and so measures the game's tone curve (frame_meta::kInput z). Direct3D 12 only.
	void shown_at_present(reshade::api::command_queue *queue, reshade::api::swapchain *swap);
	/// pretone may draw her pass before the tonemapper (an Unreal game): only then is the tone table made - on the
	/// present thread, the next time the effects run there. Elsewhere nothing of it exists.
	void set_tone_wanted(bool wanted);
	/// The depth buffer ReShade's depth add-on had bound at the last run of the effects (false: none yet). Any thread.
	bool depth_size(uint32_t &w, uint32_t &h);
	/// The tone table exists: her pass before the tonemapper waits for it.
	bool tone_ready();
	/// [tone] Exposure: her brightness in the game's scene, before its tone curve (1: as her engine drew her).
	float &tone_exposure();
	/// How many times her technique was drawn (ReShade's render-technique event): tells a caller of render_effects
	/// whether she was (not while the effects compile for a new target or reload, nor twice in a frame).
	unsigned long long her_runs();
	/// Where the engine says its frames are ("/dev/shm/astra-frame" or "Local\\AstraFrame"): mapped again at
	/// every hello (a restarted engine's ring is a new file). Present thread only.
	void set_frames_at(const char *where);
	/// Before a hello asking the engine for a larger ring: stop reading this one (on Windows a ring a reader still holds
	/// cannot grow; on Linux its layout changes) until the reply names it again (set_frames_at). Her picture is gone
	/// for the frame or two that takes. The same thread as set_frames_at.
	void let_go_of_frames();
	/// The camera being presented (absolute world) and the game's near and far clip (its depth buffer, reversed
	/// Z, is linearised with them; far 0: an infinite projection).
	void set_host(const view::Pose &host, float near_m, float far_m);
	/// How dark her shadow on the game's ground may be (0: none) - cast from her view from the sun, which the
	/// engine sends while a sun lights her.
	void set_shadow(float strength);
	/// How far her engine darkens her by the picture itself (frame_meta::kSeen): the effect does the rest.
	void set_engine_dark(float share);
	/// The cam.id whose picture is waited for (up to wait_ms) before compositing; 0: none.
	void expect_frame(unsigned long long cam_id);
	/// How long to wait for that picture (ms; 0: never, re-project the newest instead). The overlay's slider.
	float &wait_ms();
	unsigned long long wait_timeouts();
	/// Pictures uploaded so far.
	unsigned long long frames();
	/// One line for the overlay.
	const char *status();
}
