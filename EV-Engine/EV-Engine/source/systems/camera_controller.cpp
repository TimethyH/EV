/**
 *  @file camera_controller.cpp
 *
 *  @brief The fly camera (see camera_controller.h). Moved from ocean_scene.cpp in refactor step 3: the camera part of
 *  Ocean::OnUpdate, the movement keys of OnKeyPress / OnKeyRelease, OnMouseMove, OnMouseWheel, the speed tooltip of
 *  OnGUI and the editor's camera-changed lambda. Bodies as they were; the focus checks stayed in the app.
 */

#include "systems/camera_controller.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <malloc.h>
#include <Windows.h>

#include "core/camera.h"
#include "core/events.h"
#include "imgui.h"

using namespace DirectX;

namespace EV
{

// ── Initialize ───────────────────────────────────────────────────────────────────────────────────────────────────────

CameraController::CameraController(Camera& camera)
	: m_camera(camera)
{
}

CameraController::~CameraController()
{
	_aligned_free(m_pAlignedCameraData);
}

void CameraController::Initialize()
{
	m_pAlignedCameraData = (CameraData*)_aligned_malloc(sizeof(CameraData), 16);
	m_pAlignedCameraData->m_initialPosition = m_camera.GetTranslation();
	m_pAlignedCameraData->m_initialRotation = m_camera.GetRotation();
	SyncFromCamera(); // the start pose may be turned: Update rebuilds the rotation from pitch / yaw
}

// ── Update ───────────────────────────────────────────────────────────────────────────────────────────────────────────

void CameraController::Update(double deltaTime)
{
	// Update Camera
	float speedMultiplier = m_cameraSpeed * (m_shift ? 4.0f : 1.0f);
	XMVECTOR cameraTranslate = XMVectorSet(m_right - m_left, 0.0f, m_forward - m_backward, 1.0f) * speedMultiplier * static_cast<float>(deltaTime);
	XMVECTOR cameraPan = XMVectorSet(0.0f, m_up - m_down, 0.0f, 1.0f) * speedMultiplier * static_cast<float>(deltaTime);
	m_camera.Translate(cameraTranslate, Space::LOCAL);
	m_camera.Translate(cameraPan, Space::LOCAL);
	XMVECTOR cameraRotation = XMQuaternionRotationRollPitchYaw(XMConvertToRadians(m_pitch), XMConvertToRadians(m_yaw), 0.0f);
	m_camera.SetRotation(cameraRotation);
}

// ── Input ────────────────────────────────────────────────────────────────────────────────────────────────────────────

void CameraController::OnKeyPress(KeyEventArgs& e)
{
	switch (e.key)
	{
	case KeyCode::R:
		// Reset camera transform
		m_camera.SetTranslation(m_pAlignedCameraData->m_initialPosition);
		m_camera.SetRotation(m_pAlignedCameraData->m_initialRotation);
		SyncFromCamera(); // pitch / yaw of the start pose (not 0: the start pose may be turned)
		break;
	case KeyCode::Up:
	case KeyCode::W:
		// m_camera // TODO: switch to camera class movement.
		m_forward = 1.0f;
		break;
	case KeyCode::Left:
	case KeyCode::A:
		m_left = 1.0f;
		break;
	case KeyCode::Down:
	case KeyCode::S:
		m_backward = 1.0f;
		break;
	case KeyCode::Right:
	case KeyCode::D:
		m_right = 1.0f;
		break;
	case KeyCode::Q:
		m_down = 1.0f;
		break;
	case KeyCode::E:
		m_up = 1.0f;
		break;
	case KeyCode::ShiftKey:
		m_shift = true;
		break;
	}
}

void CameraController::OnKeyRelease(KeyEventArgs& e)
{
	switch (e.key)
	{
	case KeyCode::Up:
	case KeyCode::W:
		m_forward = 0.0f;
		break;
	case KeyCode::Left:
	case KeyCode::A:
		m_left = 0.0f;
		break;
	case KeyCode::Down:
	case KeyCode::S:
		m_backward = 0.0f;
		break;
	case KeyCode::Right:
	case KeyCode::D:
		m_right = 0.0f;
		break;
	case KeyCode::Q:
		m_down = 0.0f;
		break;
	case KeyCode::E:
		m_up = 0.0f;
		break;
	case KeyCode::ShiftKey:
		m_shift = false;
		break;
	}
}

void CameraController::OnMouseMove(MouseMotionEventArgs& e)
{
	const float mouseSpeed = 0.1f;

	if (e.rightButton)
	{
		m_pitch += e.deltaY * mouseSpeed;

		m_pitch = std::clamp(m_pitch, -90.0f, 90.0f);

		m_yaw += e.deltaX * mouseSpeed;
	}
}

void CameraController::OnMouseWheel(MouseWheelEventArgs& e)
{
	if (e.controlButton)
	{
		// Ctrl + scroll: camera speed, ×1.25 per notch (multiplying keeps each step the same feel at any speed).
		m_cameraSpeed = std::clamp(m_cameraSpeed * std::pow(1.25f, e.wheelDelta), 0.1f, 1000.0f);
		m_cameraSpeedChangedTime = ImGui::GetTime();
	}
	else
	{
		auto fov = m_camera.GetFov();

		fov -= e.wheelDelta;
		fov = std::clamp(fov, 12.0f, 90.0f);

		m_camera.SetFov(fov);

		char buffer[256];
		sprintf_s(buffer, "FoV: %f\n", fov);
		OutputDebugStringA(buffer);
	}
}

// ── Editor sync + GUI ────────────────────────────────────────────────────────────────────────────────────────────────

void CameraController::SyncFromCamera()
{
	XMFLOAT3 forward;
	XMStoreFloat3(&forward, XMVector3Rotate(XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f), m_camera.GetRotation()));
	m_pitch = XMConvertToDegrees(std::asin(std::clamp(-forward.y, -1.0f, 1.0f)));
	m_yaw = XMConvertToDegrees(std::atan2(forward.x, forward.z));
}

void CameraController::DrawSpeedTooltip()
{
	// Shows the new camera speed next to the mouse for 1.5 s after a Ctrl + scroll.
	if (ImGui::GetTime() - m_cameraSpeedChangedTime < 1.5)
	{
		ImGui::SetTooltip("Camera speed: %.1f m/s", m_cameraSpeed);
	}
}

}
