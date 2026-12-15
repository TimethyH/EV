/**
 *  @file ocean_spectrum.cpp
 *
 *  @brief The ocean's wave spectrum (OceanSimulation, see ocean_simulation.h): the dispersion relation, JONSWAP with
 *  the TMA depth correction, the directional spreading, H0 per cascade (CPU, uploaded as R16G16B16A16 half floats)
 *  and the wind parameters. Moved from ocean_scene.cpp in refactor step 8, bodies as they were.
 */

#include "ocean_simulation.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <random>

#include "core/EV.h"

using namespace DirectX;

float DispersionRelation(float kMag)
{
	return sqrt(9.81f * kMag * tanh(std::min(kMag * OCEAN_DEPTH, 20.0f)));
}

float DispersionDerivative(float kMag)
{
	float th = tanh(std::min(kMag * OCEAN_DEPTH, 20.0f));
	float ch = cosh(kMag * 20.0f);
	return 9.81f * (OCEAN_DEPTH * kMag / ch / ch + th) / DispersionRelation(kMag) / 2.0f;
}

float NormalizationFactor(float s)
{
	float s2 = s * s;
	float s3 = s2 * s;
	float s4 = s3 * s;
	if (s < 5) return -0.000564f * s4 + 0.00776f * s3 - 0.044f * s2 + 0.192f * s + 0.163f;
	else return -4.80e-08f * s4 + 1.07e-05f * s3 - 9.53e-04f * s2 + 5.90e-02f * s + 3.93e-01f;
}

float Cosine2s(float theta, float s)
{
	return NormalizationFactor(s) * pow(abs(cos(0.5f * theta)), 2.0f * s);
}

float SpreadPower(float omega, float peakOmega)
{
	if (omega > peakOmega)
		return 9.77f * pow(abs(omega / peakOmega), -2.5f);
	else
		return 6.97f * pow(abs(omega / peakOmega), 5.0f);
}

float TMACorrection(float omega)
{
	// Acerola uses 20 for depth
	float omegaH = omega * sqrt(OCEAN_DEPTH / 9.81f);
	if (omegaH <= 1.0f)
		return 0.5f * omegaH * omegaH;
	if (omegaH < 2.0f)
		return 1.0f - 0.5f * (2.0f - omegaH) * (2.0f - omegaH);

	return 1.0f;
}

namespace EV
{

// ── Spectrum ─────────────────────────────────────────────────────────────────────────────────────────────────────────

float OceanSimulation::DirectionSpectrum(float theta, float omega)
{
	float s = SpreadPower(omega, m_jonswapParams.peakOmega) + 16 * tanh(std::min(omega / m_jonswapParams.peakOmega, 20.0f)) * m_jonswapParams.swell * m_jonswapParams.swell;

	return std::lerp(2.0f / 3.1415f * cos(theta - m_jonswapParams.angle) * cos(theta - m_jonswapParams.angle),
					 Cosine2s(theta - m_jonswapParams.angle, s), m_jonswapParams.spreadBlend);
}

float OceanSimulation::ShortWavesFade(float kLength)
{
	return exp(-m_jonswapParams.shortWavesFade * m_jonswapParams.shortWavesFade * kLength * kLength);
}


void OceanSimulation::GenerateH0(std::shared_ptr<CommandList> commandList, const UINT cascade) {

	float patchSize = m_oceanPatchSizes[cascade];
	float deltaK = 2.0f * XM_PI / patchSize;
	float highestK = (OCEAN_SUBRES / 2.0f) * deltaK; // nyquist limit

	// moved to heap to avoid stack overflow
	std::vector<std::complex<float>> H0(OCEAN_SUBRES * OCEAN_SUBRES, { 0,0 });
	std::vector<std::complex<float>> H0Conj(OCEAN_SUBRES * OCEAN_SUBRES, { 0,0 });

	// Boundary between cascades i and i+1 at 6 wavelengths per patch of i+1: every wave is >= ~6 texels long in its
	// cascade (gasgiant's FFT-Ocean split). At the Nyquist limit the shortest waves were 2 texels long and their
	// derivatives (normals, Jacobian, foam) aliased.
	const float boundaryFactor = 6.0f;
	auto boundaryK = [&](UINT i) { return boundaryFactor * 2.0f * XM_PI / m_oceanPatchSizes[i + 1]; };
	const float lowCutoff = cascade == 0 ? 0.001f : boundaryK(cascade - 1);
	const float highCutoff = cascade + 1 < m_oceanCascadesNumber ? boundaryK(cascade) : highestK;
	for (int m = 0; m < OCEAN_SUBRES; m++) {
		for (int n = 0; n < OCEAN_SUBRES; n++) {
			// Get wave vector for this frequency
			float kx = (n - OCEAN_SUBRES / 2.0f) * deltaK;
			float ky = (m - OCEAN_SUBRES / 2.0f) * deltaK;
			float k(sqrtf(kx * kx + ky * ky));

			if (k >= lowCutoff && k <= highCutoff)
			{

			float kAngle = atan2(ky, kx);
			float omega = DispersionRelation(k);
			float dOmegadk = DispersionDerivative(k);

			float spectrum = JONSWAP(omega) * DirectionSpectrum(kAngle, omega) * ShortWavesFade(k);

			// Generate two independent gaussian random numbers
			float xiR = GaussianRandom();
			float xiI = GaussianRandom();

			// Equation 42: h0(k) = (1/√2) * (gausRandom + i*gausRandomI) * sqrt(Ph(k))
			// H0[m][n] = (1.0f / sqrtf(2.0f)) * std::complex<float>(xiR, xiI) * sqrtf(Ph);
			float amplitude = sqrtf(2.0f * spectrum * fabsf(dOmegadk) / k * deltaK * deltaK);
			H0[m * OCEAN_SUBRES + n] = std::complex<float>(xiR * amplitude, xiI * amplitude);
			}
		}
	}

	// Needs its own loop since the conjugate needs all data of H0 to be valid
	for (int m = 0; m < OCEAN_SUBRES; m++) {
		for (int n = 0; n < OCEAN_SUBRES; n++) {
			int m_minus = (OCEAN_SUBRES - m) % OCEAN_SUBRES;
			int n_minus = (OCEAN_SUBRES - n) % OCEAN_SUBRES;
			H0Conj[m * OCEAN_SUBRES + n] = std::conj(H0[m_minus * OCEAN_SUBRES + n_minus]);
		}
	}

	// TODO: the tex formats can probably be 16bit rather than 32
	// Input texture SRV
	DXGI_FORMAT H0Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	auto H0Desc = CD3DX12_RESOURCE_DESC::Tex2D(H0Format, OCEAN_SUBRES, OCEAN_SUBRES);

	// output phase texture UAV
	DXGI_FORMAT phaseFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
	auto phaseDesc = CD3DX12_RESOURCE_DESC::Tex2D(phaseFormat, OCEAN_SUBRES, OCEAN_SUBRES);
	phaseDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

	// r = foam, g = lambda * Dxz. Needs typed UAV loads of R32G32_FLOAT (TypedUAVLoadAdditionalFormats).
	DXGI_FORMAT foamFormat = DXGI_FORMAT_R32G32_FLOAT;
	auto foamDesc = CD3DX12_RESOURCE_DESC::Tex2D(foamFormat, OCEAN_SUBRES, OCEAN_SUBRES);
	foamDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;


	// Copy H0 texture data
	m_oceanCascades[cascade].H0Texture = Application::Get().CreateTexture(H0Desc);
	m_oceanCascades[cascade].H0Texture->SetName(L"H0 Texture" + std::to_wstring(cascade));

	std::vector<uint16_t> combinedData(OCEAN_SUBRES * OCEAN_SUBRES * 4);

	for (int m = 0; m < OCEAN_SUBRES; m++) {
		for (int n = 0; n < OCEAN_SUBRES; n++) {
			int index = (m * OCEAN_SUBRES + n) * 4;
			combinedData[index + 0] = FloatToHalf(H0[m * OCEAN_SUBRES + n].real());       // R: H0 real
			combinedData[index + 1] = FloatToHalf(H0[m * OCEAN_SUBRES + n].imag());       // G: H0 imaginary
			combinedData[index + 2] = FloatToHalf(H0Conj[m * OCEAN_SUBRES + n].real());   // B: H0_conj real
			combinedData[index + 3] = FloatToHalf(H0Conj[m * OCEAN_SUBRES + n].imag());   // A: H0_conj imaginary
		}
	}

	D3D12_SUBRESOURCE_DATA subData = {};
	subData.pData = combinedData.data();
	subData.RowPitch = OCEAN_SUBRES * 4 * sizeof(uint16_t); // 4 channels * 2 bytes
	subData.SlicePitch = subData.RowPitch * OCEAN_SUBRES;


	// TODO clean this up... separate the jobs properly
	// TODO also use one application get rather than keep calling it

	// Create slope output texture
	m_oceanCascades[cascade].slopeTexture = Application::Get().CreateTexture(phaseDesc);
	m_oceanCascades[cascade].slopeTexture->SetName(L"Slope Output Texture" + std::to_wstring(cascade));

	// Create phase output texture
	m_oceanCascades[cascade].displacementTexture = Application::Get().CreateTexture(phaseDesc);
	m_oceanCascades[cascade].displacementTexture->SetName(L"Displacement Output Texture" + std::to_wstring(cascade));

	// foam texture
	m_oceanCascades[cascade].foamTexture = Application::Get().CreateTexture(foamDesc);
	m_oceanCascades[cascade].foamTexture->SetName(L"Jacobian foam Texture" + std::to_wstring(cascade));



	commandList->CopyTextureSubresource(m_oceanCascades[cascade].H0Texture, 0, 1, &subData);
}

float OceanSimulation::GaussianRandom() {
	static std::random_device rd;
	static std::mt19937 gen(rd());
	static std::normal_distribution<float> dist(0.0f, 1.0f); // mean=0, std=1

	return dist(gen);
}

float OceanSimulation::JONSWAP(float omega)
{
	float sigma = (omega <= m_jonswapParams.peakOmega) ? 0.07f : 0.09f;
	float r = exp(-(omega - m_jonswapParams.peakOmega) * (omega - m_jonswapParams.peakOmega) / 2.0f / sigma / sigma / m_jonswapParams.peakOmega / m_jonswapParams.peakOmega);
	float g = 9.81f;

	float oneOverOmega = 1.0f / (omega + 1e-6f);
	float peakOmegaOverOmega = m_jonswapParams.peakOmega / omega;

	return m_jonswapParams.scale * TMACorrection(omega) * m_jonswapParams.alpha * g * g * oneOverOmega * oneOverOmega * oneOverOmega * oneOverOmega * oneOverOmega
			* exp(-1.25f * peakOmegaOverOmega * peakOmegaOverOmega * peakOmegaOverOmega * peakOmegaOverOmega) * pow(abs(m_jonswapParams.gamma), r);
}
float OceanSimulation::JonswapAlpha(float fetch, float windSpeed)
{
	return 0.076f * pow(9.81f * fetch / windSpeed / windSpeed, - 0.22f);
}

float OceanSimulation::JonswapPeakFequency(float fetch, float windSpeed)
{
	return 22.0f * pow(windSpeed * fetch / 9.81f / 9.81f, -0.33f);
}

void OceanSimulation::UpdateSpectrumParameters()
{
	// Parameter vvalues taken from: https://github.com/gasgiant/FFT-Ocean/tree/main
	m_jonswapParams.scale = 1.0f; // Used to scale the Spectrum [1.0f, 5.0f] --> Value Range
	m_jonswapParams.spreadBlend = 1.0f; // Used to blend between agitated water motion, and windDirection [0.0f, 1.0f]
	m_jonswapParams.swell = 0.198f; // Influences wave choppines, the bigger the swell, the longer the wave length [0.0f, 1.0f]
	m_jonswapParams.gamma = 3.3f; // Defines the Spectrum Peak [0.0f, 7.0f]
	m_jonswapParams.shortWavesFade = 0.01f; // [0.0f, 1.0f]

	m_jonswapParams.windDirection = 0.0f; // [0.0f, 360.0f]
	m_jonswapParams.fetch = 100000.0f; // Distance over which Wind impacts Wave Formation [0.0f, 10000.0f]
	m_jonswapParams.windSpeed = 0.5f; // [0.0f, 100.0f]

	m_jonswapParams.angle = m_jonswapParams.windDirection / 180.0f * XM_PI;
	m_jonswapParams.alpha = JonswapAlpha(m_jonswapParams.fetch, m_jonswapParams.windSpeed);
	m_jonswapParams.peakOmega = JonswapPeakFequency(m_jonswapParams.fetch, m_jonswapParams.windSpeed);
}

void OceanSimulation::RegenerateSpectrum()
{
	m_jonswapParams.angle = m_jonswapParams.windDirection / 180.0f * XM_PI;
	m_jonswapParams.alpha = JonswapAlpha(m_jonswapParams.fetch, m_jonswapParams.windSpeed);
	m_jonswapParams.peakOmega = JonswapPeakFequency(m_jonswapParams.fetch, m_jonswapParams.windSpeed);

	// Rebuilding H0 is the hitch you feel after a slider/preset change. Without an ocean it waits until one is
	// placed (AddSimulationPasses checks m_spectrumDirty).
	if (m_editor->GetBuiltInObjects("Ocean").empty())
	{
		m_spectrumDirty = true;
		return;
	}
	m_spectrumDirty = false;

	auto& cq = Application::Get().GetCommandQueue(D3D12_COMMAND_LIST_TYPE_COPY);
	auto cl = cq.GetCommandList();
	for (UINT i = 0; i < m_oceanCascadesNumber; ++i)
		GenerateH0(cl, i);
	cq.ExecuteCommandList(cl);
}

}
