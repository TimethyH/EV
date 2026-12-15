#pragma once

/**
 *  @file frame_context.h
 *
 *  @brief What every rendering system reads this frame: the camera, the sun, the Scene panel's size and the frame's
 *  two render targets. Made in refactor step 9 (docs/tasks/ocean-scene-refactor.md, §8).
 *
 *  The app fills one per frame in its frame recipe (RecordRenderGraph) and hands it to the systems' Add…Passes. Only
 *  values that belong to no single system go in here: what one system hands to the next has its own struct
 *  (EnvironmentFrame, SkyFrame, the TLAS handle), so no system can reach into another through this one.
 *  The camera is the only reference (the app owns it all frame); the rest are copies, a snapshot of this frame.
 */

#include <cstdint>
#include "systems/sun.h"
#include "DX12/render_graph.h"

namespace EV
{
	class Camera;
	struct FrameContext
	{
		const Camera& camera;
		SunState sunState;
		uint32_t viewportW;
		uint32_t viewportH;
		RGTexture hdrColor;
		RGTexture depth;
	};
}