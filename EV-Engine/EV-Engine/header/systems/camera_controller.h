#pragma once

/**
 *  @file camera_controller.h
 *
 *  @brief The fly camera: WASD / arrows + Q/E to move (Shift = 4x), right mouse drag to look around, scroll for the
 *  field of view, Ctrl + scroll for the speed, R back to the start pose. Moved out of the ocean app in refactor step 3
 *  (docs/tasks/ocean-scene-refactor.md), names and bodies as they were.
 *
 *  The app owns the Camera and one CameraController made from it. Construct it, call Initialize() once the camera
 *  has its start pose, Update() every frame, and pass the input events on while the scene viewport has focus. The
 *  controller never asks the editor: deciding who gets the keys and the mouse stays the app's job.
 */

#include <DirectXMath.h>

// core/events.h declares these outside namespace EV.
class KeyEventArgs;
class MouseMotionEventArgs;
class MouseWheelEventArgs;

namespace EV
{
	class Camera;

	class CameraController
	{
	public:
		explicit CameraController(Camera& camera);
		~CameraController();
		CameraController(const CameraController&) = delete;
		CameraController& operator=(const CameraController&) = delete;

		// Remembers the camera's pose now as the one R goes back to, and takes pitch / yaw from it.
		void Initialize();

		// Moves the camera by the held keys and turns it to pitch / yaw.
		void Update(double deltaTime);

		// Movement keys and R. Call only while the viewport has the keyboard.
		void OnKeyPress(KeyEventArgs& e);
		// Always call: a key let go over a panel must still stop the camera.
		void OnKeyRelease(KeyEventArgs& e);
		// Right mouse drag turns the camera. Call only while the viewport has the mouse.
		void OnMouseMove(MouseMotionEventArgs& e);
		// Ctrl + scroll: speed; scroll: field of view. Call only while the viewport has the mouse.
		void OnMouseWheel(MouseWheelEventArgs& e);

		// Something else moved the camera (the editor opened a scene or stopped playing): take pitch and yaw from its
		// rotation, else the next Update turns it back.
		void SyncFromCamera();

		// Shows the new camera speed next to the mouse for 1.5 s after a Ctrl + scroll (during the GUI frame).
		void DrawSpeedTooltip();

	private:
		// ── The camera ──
		Camera& m_camera;

		struct alignas(16) CameraData
		{
			DirectX::XMVECTOR m_initialPosition;
			DirectX::XMVECTOR m_initialRotation;
		};
		CameraData* m_pAlignedCameraData = nullptr;

		// ── Camera Controls ──
		float m_forward = 0.0f;
		float m_backward = 0.0f;
		float m_left = 0.0f;
		float m_right = 0.0f;
		float m_up = 0.0f;
		float m_down = 0.0f;

		float m_pitch = 0.0f;
		float m_yaw = 0.0f;

		bool m_shift = false;
		float m_cameraSpeed = 16.0f;             // m/s for WASD/QE (Shift = 4×); Ctrl + scroll changes it
		double m_cameraSpeedChangedTime = -10.0; // ImGui time of the last change: shows the speed for a moment
	};
}
