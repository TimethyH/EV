/**
 *  @file sun.cpp
 *
 *  @brief The sun (see sun.h). Moved from ocean_scene.cpp in refactor step 4: UpdateSunFromTimeOfDay, the directional
 *  light block of Ocean::OnUpdate, the sun half of GetPtSunConstants (now GetState; the camera's height stays with the
 *  path tracer), the "Directional Light" + "Time of day" sections of DrawLightParameters and the sun disk lines of
 *  DrawPathTracingPanel. Bodies as they were.
 */

#include "systems/sun.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/camera.h"
#include "imgui.h"

using namespace DirectX;

namespace EV
{

// ── Initialize ───────────────────────────────────────────────────────────────────────────────────────────────────────

void Sun::Initialize()
{
	// The sun is part of the presets; Update fills in the directions every frame.
	m_directionalLights.resize(1);

	// SKY-6a: the sun starts where it stands right now (PC clock + time zone; latitude/longitude from TimeOfDay's
	// defaults). A "--preset" turns this off again, so its own sun wins.
	ReadPcClock(m_timeOfDay);
}

// ── Update ───────────────────────────────────────────────────────────────────────────────────────────────────────────

void Sun::Update(double deltaTime, const Camera& camera)
{
	UpdateSunFromTimeOfDay(static_cast<float>(deltaTime)); // SKY-6a: before the sky reads the sun this frame

	XMMATRIX viewMatrix = camera.GetViewMatrix();

	// The sun is the only directional light: the raster shaders (pixel.hlsl, ocean_pixel.hlsl) read DirectionalLights[0].
	for (DirectionalLight& l : m_directionalLights)
	{
		XMVECTOR positionWS = XMLoadFloat3(&l.position);

		XMVECTOR directionWS = XMVector3Normalize(XMVectorNegate(positionWS));
		XMVECTOR directionVS = XMVector3TransformNormal(directionWS, viewMatrix);

		XMStoreFloat4(&l.directionWS, directionWS);
		XMStoreFloat4(&l.directionVS, directionVS);
	}
}

// SKY-6a: while "Sun from time of day" is on, the directional light's Position follows the clock (the PC's, the
// panel's, or a running one with Play). The direction comes from SunDirectionFromTimeOfDay (sun_position.cpp), then
// "North" turns the compass around +y. Position only changes once the sun moved more than 0.1° (the real sun moves
// that in ~24 s): every change restarts the path tracer's average and, once the sun stays put for 8 frames, rebakes
// the physical sky's environment, so a sun that creeps every frame would never get its bake.
void Sun::UpdateSunFromTimeOfDay(float deltaSeconds)
{
	if (!m_sunFromTimeOfDay)
	{
		return;
	}
	if (m_timeOfDayPlaying)
	{
		// Wrap at midnight into the next day (and the next year after day 364), so a long Play keeps going.
		m_timeOfDay.clockHours += deltaSeconds * m_timeOfDaySpeed / 3600.0f;
		while (m_timeOfDay.clockHours >= 24.0f)
		{
			m_timeOfDay.clockHours -= 24.0f;
			m_timeOfDay.dayOfYear = (m_timeOfDay.dayOfYear + 1) % 365;
		}
	}
	else if (m_timeOfDayFollowPcClock)
	{
		ReadPcClock(m_timeOfDay);
	}

	const XMFLOAT3 local = SunDirectionFromTimeOfDay(m_timeOfDay); // +x east, +y up, +z north
	const float north = XMConvertToRadians(m_northDegrees);
	// North turned from +z towards +x by "North" degrees (east follows, 90° clockwise seen from above).
	const XMVECTOR toSun = XMVector3Normalize(XMVectorSet(
		local.x * cosf(north) + local.z * sinf(north),
		local.y,
		-local.x * sinf(north) + local.z * cosf(north), 0.0f));

	XMFLOAT3& position = m_directionalLights[0].position;
	const XMVECTOR current = XMLoadFloat3(&position);
	const float distance = XMVectorGetX(XMVector3Length(current));
	const float cosMoved = distance > 0.0f ? XMVectorGetX(XMVector3Dot(current / distance, toSun)) : -1.0f;
	const float cosStep = cosf(XMConvertToRadians(0.1f));
	if (cosMoved < cosStep)
	{
		// Keep the old distance: the raster lights from Position towards the origin, only the direction matters.
		XMStoreFloat3(&position, toSun * (distance > 1.0f ? distance : 500.0f));
	}
}

// ── State ────────────────────────────────────────────────────────────────────────────────────────────────────────────

SunState Sun::GetState() const
{
	SunState state;
	// The raster passes light FROM "Position" towards the origin, so the sun itself sits in direction +Position.
	XMStoreFloat3(&state.direction, XMVector3Normalize(XMLoadFloat3(&m_directionalLights[0].position)));
	const float cosThetaMax = cosf(XMConvertToRadians(m_ptSunRadiusDegrees));
	// Ω from the same float cos the shader tests against (1 − cosThetaMax is exact in float: Sterbenz).
	const float solidAngle = 2.0f * XM_PI * (1.0f - cosThetaMax);
	// L = E / Ω: the irradiance E facing the sun, spread over the disk.
	const float scale = (m_ptSunEnabled && solidAngle > 0.0f) ? m_ptSunIrradiance / solidAngle : 0.0f;
	const XMFLOAT4& color = m_directionalLights[0].color;
	state.cosThetaMax = cosThetaMax;
	state.diskRadiance = XMFLOAT3(color.x * scale, color.y * scale, color.z * scale);
	// The sky's sun (Sky View LUT, aerial perspective): not switched off with the disk, the glow is there even when
	// the disk itself isn't drawn.
	state.illuminance = XMFLOAT3(color.x * m_ptSunIrradiance, color.y * m_ptSunIrradiance, color.z * m_ptSunIrradiance);
	// SKY-6a: a playing time of day never stands still for the panorama bake's 8 frames.
	state.playing = m_sunFromTimeOfDay && m_timeOfDayPlaying;
	return state;
}

void Sun::ApplyPreset(const XMFLOAT3& position, const XMFLOAT4& color)
{
	m_directionalLights[0].position = position;
	m_directionalLights[0].color = color;
	m_sunFromTimeOfDay = false; // SKY-6a: the preset's sun, not the clock's (tick "Sun from time of day" to go back)
}

// ── Panels ───────────────────────────────────────────────────────────────────────────────────────────────────────────

void Sun::DrawPanel()
{
	bool paramsChanged = false;

	if (ImGui::CollapsingHeader("  Directional Light", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::Indent();
		ImGui::BeginDisabled(m_sunFromTimeOfDay); // SKY-6a: the clock sets it then
		paramsChanged |= ImGui::DragFloat3("Position", &m_directionalLights[0].position.x, 0.1f);
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("World-space position (used to derive light direction). Set by the clock while \"Sun from time of day\" is on.");
		ImGui::EndDisabled();
		ImGui::Text("Color");
		paramsChanged |= ImGui::ColorEdit4("##dirColor", &m_directionalLights[0].color.x,
			ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);
		ImGui::Unindent();
	}

	// SKY-6a: the sun from a place + a clock time (sun_position.cpp). Any change moves Position next frame
	// (UpdateSunFromTimeOfDay), which restarts the path tracer's average and rebakes the physical sky.
	if (ImGui::CollapsingHeader("  Time of day", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::Indent();
		ImGui::Checkbox("Sun from time of day", &m_sunFromTimeOfDay);
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("The sun's direction from latitude, date and clock time. Loading a preset turns it off.");
		ImGui::BeginDisabled(!m_sunFromTimeOfDay);
		ImGui::DragFloat("Latitude", &m_timeOfDay.latitudeDegrees, 0.1f, -90.0f, 90.0f, "%.2f deg");
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("North positive. 52 = the middle of the Netherlands, 0 = equator, 66.6 = Arctic circle.");
		ImGui::DragFloat("Longitude", &m_timeOfDay.longitudeDegrees, 0.1f, -180.0f, 180.0f, "%.2f deg");
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("East positive. Shifts solar noon: 15 degrees = 1 hour.");
		ImGui::Checkbox("Follow PC clock", &m_timeOfDayFollowPcClock);
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Date, time and UTC offset from Windows, every frame. Untick to set them yourself.");
		ImGui::BeginDisabled(m_timeOfDayFollowPcClock && !m_timeOfDayPlaying);
		// Day of year as a date (a normal year, no Feb 29), so the slider reads like a calendar.
		static const char* const monthNames[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
		static const int monthDays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
		int month = 0;
		int dayInMonth = m_timeOfDay.dayOfYear;
		while (month < 11 && dayInMonth >= monthDays[month])
		{
			dayInMonth -= monthDays[month];
			++month;
		}
		char dateText[32];
		sprintf_s(dateText, "%%d  (%d %s)", dayInMonth + 1, monthNames[month]);
		ImGui::SliderInt("Day of year", &m_timeOfDay.dayOfYear, 0, 364, dateText);
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("N: 0 = January 1. Solstices ~171 (Jun 21) and ~354 (Dec 21), equinoxes ~80 (Mar 21) and ~265 (Sep 22).");
		const int clockMinutes = static_cast<int>(m_timeOfDay.clockHours * 60.0f);
		char clockText[32];
		sprintf_s(clockText, "%02d:%02d", clockMinutes / 60, clockMinutes % 60);
		ImGui::SliderFloat("Clock time", &m_timeOfDay.clockHours, 0.0f, 23.99f, clockText);
		ImGui::DragFloat("UTC offset", &m_timeOfDay.utcOffsetHours, 0.25f, -12.0f, 14.0f, "%+.2f h");
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("The clock's offset from UTC, summer time included (Netherlands: +1 winter, +2 summer).");
		ImGui::EndDisabled();
		if (ImGui::Button(m_timeOfDayPlaying ? "Pause" : "Play"))
		{
			m_timeOfDayPlaying = !m_timeOfDayPlaying;
			if (m_timeOfDayPlaying)
			{
				m_timeOfDayFollowPcClock = false; // Play runs its own clock from the time shown
			}
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(120.0f);
		ImGui::DragFloat("Speed", &m_timeOfDaySpeed, 10.0f, 1.0f, 86400.0f, "%.0f x");
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Simulated seconds per real second: 600 = 10 minutes per second, 3600 = 1 hour per second.");
		ImGui::DragFloat("North", &m_northDegrees, 0.5f, -180.0f, 180.0f, "%.1f deg");
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Turns the compass around the up axis: 0 = north is +z (east +x), 90 = north is +x.");
		// The function's own answer, before "North": elevation above the horizon, azimuth clockwise from north.
		const XMFLOAT3 local = SunDirectionFromTimeOfDay(m_timeOfDay);
		const float elevation = XMConvertToDegrees(asinf(std::clamp(local.y, -1.0f, 1.0f)));
		float azimuth = XMConvertToDegrees(atan2f(local.x, local.z));
		if (azimuth < 0.0f)
		{
			azimuth += 360.0f;
		}
		ImGui::Text("Declination %.2f deg, hour angle %.2f deg", SunDeclinationDegrees(m_timeOfDay.dayOfYear),
			SolarHourAngleDegrees(m_timeOfDay));
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Declination: the sun's height above the sky's equator (date). Hour angle: 0 at solar noon, 15 deg per hour.");
		ImGui::Text("Sun: elevation %.1f deg, azimuth %.1f deg%s", elevation, azimuth, elevation < 0.0f ? " (night)" : "");
		if (ImGui::IsItemHovered()) ImGui::SetTooltip("Azimuth from north, clockwise: 90 = east, 180 = south, 270 = west.");
		ImGui::EndDisabled();
		ImGui::Unindent();
	}
}

void Sun::DrawSunDiskPanel()
{
	// M3 5d: the sun disk. Direction + color come from the Directional Light panel. Turn it off for a sky HDR that
	// already contains a sun (sky4k has none), or that sun is counted twice.
	ImGui::Checkbox("Sun disk", &m_ptSunEnabled);
	ImGui::DragFloat("Sun radius (deg)", &m_ptSunRadiusDegrees, 0.01f, 0.05f, 20.0f, "%.4f");
	if (ImGui::IsItemHovered()) ImGui::SetTooltip("Angular RADIUS. Real sun: 0.2666. A big disk (5-10) makes BSDF-only converge fast for A/B tests.");
	ImGui::DragFloat("Sun irradiance", &m_ptSunIrradiance, 0.1f, 0.0f, 1000.0f);
	if (ImGui::IsItemHovered()) ImGui::SetTooltip("E facing the sun, x the light's colour. Radiance on the disk = E / solid angle.");
}

}
