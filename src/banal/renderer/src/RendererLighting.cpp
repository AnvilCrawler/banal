// banal/rhi/RendererLighting.cpp — M12 lighting stack (spec 06).
#include <banal/renderer/RendererLighting.hpp>

#include <cmath>

namespace banal::rhi {

f32 Length(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

Vec3 Normalize(const Vec3& v) {
	const f32 len = Length(v);
	if (len <= 1e-8f) {
		return Vec3{0.0f, 0.0f, -1.0f};
	}
	return Vec3{v.x / len, v.y / len, v.z / len};
}

// ---------------------------------------------------------------------------
// Mat4 (column-major, GLSL layout).
// ---------------------------------------------------------------------------

Mat4 Mat4::Identity() {
	Mat4 m;
	m.m[0] = 1.0f;
	m.m[5] = 1.0f;
	m.m[10] = 1.0f;
	m.m[15] = 1.0f;
	return m;
}

Mat4 Mat4::Ortho(f32 left, f32 right, f32 bottom, f32 top, f32 nearZ, f32 farZ) {
	Mat4 m;
	m.m[0] = 2.0f / (right - left);
	m.m[5] = 2.0f / (top - bottom);
	m.m[10] = -2.0f / (farZ - nearZ);
	m.m[12] = -(right + left) / (right - left);
	m.m[13] = -(top + bottom) / (top - bottom);
	m.m[14] = -(farZ + nearZ) / (farZ - nearZ);
	m.m[15] = 1.0f;
	return m;
}

Mat4 Mat4::LookAt(const Vec3& eye, const Vec3& center, const Vec3& up) {
	const Vec3 forward = Normalize(center - eye);
	const Vec3 side = Normalize(forward.Cross(up));
	const Vec3 trueUp = side.Cross(forward);

	Mat4 m = Identity();
	m.m[0] = side.x;
	m.m[4] = side.y;
	m.m[8] = side.z;
	m.m[1] = trueUp.x;
	m.m[5] = trueUp.y;
	m.m[9] = trueUp.z;
	m.m[2] = -forward.x;
	m.m[6] = -forward.y;
	m.m[10] = -forward.z;
	m.m[12] = -side.Dot(eye);
	m.m[13] = -trueUp.Dot(eye);
	m.m[14] = forward.Dot(eye);
	return m;
}

Mat4 Mat4::Multiply(const Mat4& o) const {
	Mat4 r;
	for (u32 col = 0; col < 4u; ++col) {
		for (u32 row = 0; row < 4u; ++row) {
			f32 sum = 0.0f;
			for (u32 k = 0; k < 4u; ++k) {
				sum += m[k * 4u + row] * o.m[col * 4u + k];
			}
			r.m[col * 4u + row] = sum;
		}
	}
	return r;
}

Vec4 Mat4::TransformPoint(const Vec4& p) const {
	Vec4 r;
	r.x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12] * p.w;
	r.y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13] * p.w;
	r.z = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14] * p.w;
	r.w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15] * p.w;
	return r;
}

Mat4 MakeLightViewProj(const Vec3& sunDirection, f32 orthoSize, f32 nearZ, f32 farZ) {
	const Vec3 dir = Normalize(sunDirection);
	const Vec3 eye = dir * -farZ;
	const Vec3 up = std::fabs(dir.y) > 0.9f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
	const Mat4 view = Mat4::LookAt(eye, Vec3{0.0f, 0.0f, 0.0f}, up);
	const Mat4 proj = Mat4::Ortho(-orthoSize, orthoSize, -orthoSize, orthoSize, nearZ, farZ);
	return proj.Multiply(view);
}

// ---------------------------------------------------------------------------
// Light buffer packing (layout documented in RendererLighting.hpp).
// ---------------------------------------------------------------------------

std::vector<u8> PackLightBuffer(const std::vector<Light>& lights) {
	std::vector<u8> bytes(kLightHeaderBytes + lights.size() * kLightRecordBytes, 0u);
	auto putU32 = [&bytes](u32 byteOffset, u32 value) {
		bytes[byteOffset] = static_cast<u8>(value & 0xFFu);
		bytes[byteOffset + 1u] = static_cast<u8>((value >> 8) & 0xFFu);
		bytes[byteOffset + 2u] = static_cast<u8>((value >> 16) & 0xFFu);
		bytes[byteOffset + 3u] = static_cast<u8>((value >> 24) & 0xFFu);
	};
	auto putF32 = [&bytes](u32 byteOffset, f32 value) {
		for (u32 b = 0; b < 4u; ++b) {
			bytes[byteOffset + b] = reinterpret_cast<const u8*>(&value)[b];
		}
	};

	putU32(0, static_cast<u32>(lights.size()));
	for (std::size_t i = 0; i < lights.size(); ++i) {
		const Light& light = lights[i];
		const u32 base = kLightHeaderBytes + static_cast<u32>(i) * kLightRecordBytes;
		const Vec3 pos = light.type == LightType::Point ? light.position : Vec3{0.0f, 0.0f, 0.0f};
		putF32(base + 0u, pos.x);
		putF32(base + 4u, pos.y);
		putF32(base + 8u, pos.z);
		putF32(base + 12u, light.type == LightType::Point ? 1.0f : 0.0f);
		putF32(base + 16u, light.direction.x);
		putF32(base + 20u, light.direction.y);
		putF32(base + 24u, light.direction.z);
		putF32(base + 28u, light.intensity);
		putF32(base + 32u, light.color.r);
		putF32(base + 36u, light.color.g);
		putF32(base + 40u, light.color.b);
		putF32(base + 44u, light.type == LightType::Point ? light.range : 0.0f);
	}
	return bytes;
}

// ---------------------------------------------------------------------------
// GLSL sources (runtime-compiled to SPIR-V by ShaderCompiler).
// ---------------------------------------------------------------------------

const char* ShadowDepthVertexGLSL() {
	return R"GLSL(#version 450
layout(location = 0) in vec3 aPos;
layout(push_constant) uniform PushShadow { vec4 pad; vec4 params; mat4 lightViewProj; } push;
void main() {
	gl_Position = push.lightViewProj * vec4(aPos, 1.0);
}
)GLSL";
}

const char* ShadowDepthFragmentGLSL() {
	return R"GLSL(#version 450
layout(location = 0) out float oDepth;
void main() {
	oDepth = gl_FragCoord.z;
}
)GLSL";
}

const char* LightingMainVertexGLSL() {
	return R"GLSL(#version 450
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec3 vWorldPos;
layout(location = 2) out vec2 vUv;
void main() {
	gl_Position = vec4(aPos, 1.0);
	vNormal = aNormal;
	vWorldPos = aPos;
	vUv = aUv;
}
)GLSL";
}

const char* LightingMainFragmentGLSL() {
	return R"GLSL(#version 450
layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vWorldPos;
layout(location = 2) in vec2 vUv;
layout(location = 0) out vec4 oColor;
layout(set = 0, binding = 0) uniform sampler2D uShadowMap;
layout(set = 0, binding = 1, std430) buffer LightBlock { uvec4 uCount; vec4 uLights[]; } lights;
layout(push_constant) uniform PushPBR { vec4 uAlbedo; vec4 uParams; mat4 uLightViewProj; } push;

const float PI = 3.141592653589793;

float ShadowPCF(vec4 lightClip) {
	vec3 proj = lightClip.xyz / lightClip.w;
	vec2 uv = proj.xy * 0.5 + 0.5;
	if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
		return 1.0;
	}
	float bias = 0.0025;
	vec2 texel = 1.0 / vec2(textureSize(uShadowMap, 0));
	float sum = 0.0;
	for (int y = -1; y <= 1; ++y) {
		for (int x = -1; x <= 1; ++x) {
			float d = texture(uShadowMap, uv + vec2(float(x), float(y)) * texel).r;
			sum += (proj.z - bias <= d) ? 1.0 : 0.0;
		}
	}
	return sum / 9.0;
}

vec3 FresnelSchlick(float cosTheta, vec3 f0) {
	return f0 + (1.0 - f0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

float D_GGX(float noh, float a) {
	float a2 = a * a;
	float denom = noh * noh * (a2 - 1.0) + 1.0;
	return a2 / (PI * denom * denom + 1e-7);
}

float G_Smith(float nov, float nol, float a) {
	float a2 = a * a;
	float gv = nov * sqrt(a2 + (1.0 - a2) * nov * nov);
	float gl = nol * sqrt(a2 + (1.0 - a2) * nol * nol);
	return 0.25 / (gv + gl + 1e-7);
}

void main() {
	vec3 n = normalize(vNormal);
	vec3 v = vec3(0.0, 0.0, 1.0);
	vec3 albedo = push.uAlbedo.rgb;
	float metallic = clamp(push.uParams.x, 0.0, 1.0);
	float roughness = clamp(push.uParams.y, 0.05, 1.0);
	float ao = clamp(push.uParams.z, 0.0, 1.0);
	float a = roughness * roughness;
	vec3 f0 = mix(vec3(0.04), albedo, metallic);
	vec3 diffuseColor = albedo * (1.0 - metallic);
	vec3 color = vec3(0.0);

	uint count = lights.uCount.x;
	for (uint i = 0; i < count; ++i) {
		vec4 posType = lights.uLights[3u * i];
		vec4 dirIntensity = lights.uLights[3u * i + 1u];
		vec4 colorRange = lights.uLights[3u * i + 2u];
		vec3 lightColor = colorRange.rgb * dirIntensity.w;
		vec3 L;
		float attenuation = 1.0;
		float shadow = 1.0;
		if (posType.w < 0.5) {
			L = normalize(-dirIntensity.xyz);
			shadow = ShadowPCF(push.uLightViewProj * vec4(vWorldPos, 1.0));
		} else {
			vec3 toLight = posType.xyz - vWorldPos;
			float dist = length(toLight);
			L = toLight / max(dist, 1e-6);
			if (colorRange.w > 0.0) {
				attenuation = clamp(1.0 - dist / colorRange.w, 0.0, 1.0);
			}
			attenuation *= attenuation;
		}

		vec3 h = normalize(v + L);
		float nov = max(dot(n, v), 1e-4);
		float nol = max(dot(n, L), 0.0);
		float noh = max(dot(n, h), 0.0);
		float voh = max(dot(v, h), 0.0);
		vec3 f = FresnelSchlick(voh, f0);
		vec3 spec = D_GGX(noh, a) * G_Smith(nov, nol, a) * f / (4.0 * nov * nol + 1e-4);
		vec3 kd = diffuseColor / PI;
		color += (kd * (1.0 - f) + spec) * lightColor * nol * attenuation * shadow;
	}
	oColor = vec4(color * ao, 1.0);
}
)GLSL";
}

const char* GTAOVertexGLSL() {
	return R"GLSL(#version 450
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUv;
layout(location = 0) out vec2 vUv;
void main() {
	gl_Position = vec4(aPos, 1.0);
	vUv = aUv;
}
)GLSL";
}

const char* GTAOFragmentGLSL() {
	return R"GLSL(#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out float oAo;
layout(set = 0, binding = 2) uniform sampler2D uSceneColor;

float Luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

void main() {
	float center = Luminance(texture(uSceneColor, vUv).rgb);
	float occ = 0.0;
	vec2 texel = 1.0 / vec2(textureSize(uSceneColor, 0));
	for (int i = 0; i < 8; ++i) {
		float ang = float(i) * 0.7853981634;
		vec2 dir = vec2(cos(ang), sin(ang));
		for (int s = 1; s <= 4; ++s) {
			float r = float(s) / 4.0 * 4.0;
			float l = Luminance(texture(uSceneColor, vUv + dir * r * texel).rgb);
			occ += clamp(center - l, 0.0, 1.0);
		}
	}
	oAo = clamp(1.0 - occ / 32.0, 0.0, 1.0);
}
)GLSL";
}

const char* CompositeVertexGLSL() {
	return R"GLSL(#version 450
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUv;
layout(location = 0) out vec2 vUv;
void main() {
	gl_Position = vec4(aPos, 1.0);
	vUv = aUv;
}
)GLSL";
}

const char* CompositeFragmentGLSL() {
	return R"GLSL(#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oColor;
layout(set = 0, binding = 2) uniform sampler2D uSceneColor;
layout(set = 0, binding = 3) uniform sampler2D uAo;
layout(push_constant) uniform PushComposite { vec4 uAlbedo; vec4 uParams; vec4 uExtra; } push;

const float PI = 3.141592653589793;

float Luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

vec3 SkyColor(vec3 dir) {
	vec3 zenith = vec3(0.12, 0.22, 0.45);
	vec3 horizon = vec3(0.55, 0.42, 0.32);
	vec3 ground = vec3(0.05, 0.05, 0.06);
	float t = clamp(dir.z * 0.5 + 0.5, 0.0, 1.0);
	return dir.z >= 0.0 ? mix(horizon, zenith, t) * 1.2 : ground;
}

vec3 ACESFilm(vec3 x) {
	return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
	vec3 hdr = texture(uSceneColor, vUv).rgb;
	float ao = texture(uAo, vUv).r;

	// Simple bloom: threshold + 3x3 taps at radius 2.
	vec2 texel = 1.0 / vec2(textureSize(uSceneColor, 0));
	vec3 bloom = vec3(0.0);
	for (int y = -2; y <= 2; y += 2) {
		for (int x = -2; x <= 2; x += 2) {
			vec3 c = texture(uSceneColor, vUv + vec2(float(x), float(y)) * texel * 2.0).rgb;
			bloom += max(c - 1.0, vec3(0.0));
		}
	}
	bloom /= 9.0;
	hdr += bloom * push.uExtra.y;

	// Analytic-sky IBL, split-sum approximation (irradiance + specular).
	vec3 n = vec3(0.0, 0.0, 1.0);
	float roughness = clamp(push.uExtra.x, 0.0, 1.0);
	vec3 irradiance = SkyColor(n) * (0.6 + 0.4 * (1.0 - roughness));
	vec3 specularIBL = SkyColor(reflect(vec3(0.0, 0.0, -1.0), n)) * vec3(0.04) * 0.5;
	float lum = Luminance(hdr);
	vec3 ambient = (irradiance + specularIBL) * ao * (0.25 + 0.75 * clamp(lum, 0.0, 1.0));

	vec3 color = hdr + ambient;
	color *= push.uExtra.z; // exposure
	color = ACESFilm(color);
	color = pow(color, vec3(1.0 / 2.2));
	oColor = vec4(color, 1.0);
}
)GLSL";
}

LightingShaders MakeLightingShaders() {
	LightingShaders s;
	s.shadowVertex = Shader::MakeVertex("shadow_depth_vert");
	s.shadowVertex.source = ShadowDepthVertexGLSL();
	s.shadowFragment = Shader::MakeFragment("shadow_depth_frag");
	s.shadowFragment.source = ShadowDepthFragmentGLSL();
	s.mainVertex = Shader::MakeVertex("lighting_main_vert");
	s.mainVertex.source = LightingMainVertexGLSL();
	s.mainFragment = Shader::MakeFragment("lighting_main_frag");
	s.mainFragment.source = LightingMainFragmentGLSL();
	s.gtaoVertex = Shader::MakeVertex("gtao_vert");
	s.gtaoVertex.source = GTAOVertexGLSL();
	s.gtaoFragment = Shader::MakeFragment("gtao_frag");
	s.gtaoFragment.source = GTAOFragmentGLSL();
	s.compositeVertex = Shader::MakeVertex("composite_vert");
	s.compositeVertex.source = CompositeVertexGLSL();
	s.compositeFragment = Shader::MakeFragment("composite_frag");
	s.compositeFragment.source = CompositeFragmentGLSL();
	return s;
}

const char* const kShadowDepthPassName = "ShadowDepth";
const char* const kLightingMainPassName = "LightingMain";
const char* const kGTAOPassName = "GTAO";
const char* const kCompositeHDRPassName = "CompositeHDR";

PassList BuildLighting() {
	PassList list;

	Pass prepass;
	prepass.name = "DepthNormalPrepass";
	prepass.clearDepth = 1.0f;
	list.Add(std::move(prepass));

	Pass forward;
	forward.name = "ForwardPlus";
	forward.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
	list.Add(std::move(forward));

	Pass post;
	post.name = "PostHDR";
	post.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
	list.Add(std::move(post));

	Pass shadow;
	shadow.name = kShadowDepthPassName;
	shadow.clearColor = {1.0f, 1.0f, 1.0f, 1.0f};
	list.Add(std::move(shadow));

	Pass main;
	main.name = kLightingMainPassName;
	main.clearColor = {0.0f, 0.0f, 0.0f, 0.0f};
	list.Add(std::move(main));

	Pass gtao;
	gtao.name = kGTAOPassName;
	gtao.clearColor = {1.0f, 1.0f, 1.0f, 1.0f};
	list.Add(std::move(gtao));

	Pass composite;
	composite.name = kCompositeHDRPassName;
	composite.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
	list.Add(std::move(composite));

	return list;
}

const PassList& GetLightingPassList() {
	static const PassList kLighting = BuildLighting();
	return kLighting;
}

} // namespace banal::rhi