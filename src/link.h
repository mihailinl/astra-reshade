#pragma once
// The link to the Astra avatar engine's game bridge (BRIDGE.md): a WebSocket on 127.0.0.1. Once per
// presented frame it sends her placement and the game's NEWEST camera (the provider's), and tells the
// compositor which camera is being PRESENTED (the provider's camera `camera_delay` writes back: a game with a
// render thread presents a frame its game thread has already moved past).
//
// Coordinates: the provider's (glTF world, metres) minus a floating origin near her, so the engine's f32
// stays precise in a world kilometres wide. Cameras sent are remembered by id (64 of them): the compositor
// re-projects a picture from the camera it was drawn with, looked up here.
#include "carry.h"
#include "view.h"
#include <string>

namespace enginelink
{
	void start(int port, const std::string &token);
	/// FreeLibrary only (at process exit the link thread is already gone).
	void stop();
	/// Once per presented frame, before the effects (the present event). backbuffer: the game's picture size.
	void frame(int backbuffer_w, int backbuffer_h);
	bool connected();

	/// The camera (absolute world) a picture was drawn with, the projection aspect it was drawn at, and the
	/// floating origin then (what the engine calls world in that frame = absolute - origin).
	bool pose_of(unsigned long long cam_id, view::Pose &out, float &aspect, double origin[3]);
	/// From where she was when the camera `cam_id` was sent to where she is in the presented frame: an older picture of her
	/// moves along (carry.h).
	bool carried_since(unsigned long long cam_id, carry::Carry &out);
	/// The same for a picture she is a star in (carry::flown): `pos`, in the engine's world, and `vel` are the star's in it.
	bool flown_since(unsigned long long cam_id, const double pos[3], const float vel[3], carry::Carry &out);
	/// Her in the picture of the camera being presented: how far she moved from one frame to the next, for her motion
	/// vectors into the game's upscaler.
	bool shown_her(carry::Seen &out);
	/// The revision of the bone list (her feet, hello_rules::Bone) the last hello reply on this connection streams: a
	/// frame's bone section is read only while its REV is this (0: none - no reply yet, or an engine without bones).
	int bones_rev();

	/// How much wider than the screen she is drawn (hello_rules::kEdgeRoom unless said; 1: no room), for a check in a game.
	void set_edge_room(double room);

	/// Milliseconds old the provider camera matched to the presented frame must be (CameraRing::get_by_age), when
	/// camera_delay_auto() is off (the overlay's slider, saved in ReShade.ini as CameraDelayMs); ignored while
	/// auto is on. Not a count of ring slots - 0.2.4's count-for-rate mix-up is camera_pace.h's story.
	int &camera_delay();
	/// Measure the delay (camera_pace.h) instead of asking the user to find it by hand (the overlay's checkbox,
	/// saved in ReShade.ini; default on).
	bool &camera_delay_auto();
	/// The delay (ms) actually in use this frame - camera_delay() while auto is off, the measured value while it
	/// is on (for the overlay to show what auto chose).
	int camera_delay_effective();
	/// Her size on top of the provider's (the overlay's slider).
	float &size();
	/// Show her at all (the overlay's checkbox).
	bool &enabled();
	/// Her engine darkens her by what the picture shows, where it can (`light.seen`); off: the effect does, as for an older
	/// engine. ReShade.ini [ASTRA] EngineLight, for comparing the two.
	bool &engine_light();

	struct Stats
	{
		unsigned long long sent, received, rebases, cams;
		bool answered; // the engine's hello came on this connection
		bool provider_fresh, provider_visible;
		bool present_callback; // the provider writes its camera from the present callback (no camera delay)
		long long camera_age_ms;
		double callback_ms; // how long the provider's present callback took this frame
	};
	Stats stats();
	/// The engine's last message, for the overlay.
	std::string last_event();
}
