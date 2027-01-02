// banal/rhi/RendererLighting.cpp — M12 lighting stack (spec 06).
#include <banal/renderer/RendererLighting.hpp>

#include <cmath>
#include <cstring>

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
	// Sit the eye mid-way between the near and far planes so the origin — and
	// the scene around it — is comfortably inside the shadow volume.
	const Vec3 eye = dir * (-0.5f * (nearZ + farZ));
	const Vec3 up = std::fabs(dir.y) > 0.9f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
	const Mat4 view = Mat4::LookAt(eye, Vec3{0.0f, 0.0f, 0.0f}, up);
	const Mat4 proj = Mat4::Ortho(-orthoSize, orthoSize, -orthoSize, orthoSize, nearZ, farZ);
	return proj.Multiply(view);
}

Mat4 MakeCameraViewProj() {
	const Mat4 proj = Mat4::Ortho(-kLightingCameraOrthoSize, kLightingCameraOrthoSize,
	                              -kLightingCameraOrthoSize, kLightingCameraOrthoSize,
	                              kLightingCameraNear, kLightingCameraFar);
	return proj.Multiply(
	    Mat4::LookAt(kLightingCameraEye, kLightingCameraCenter, Vec3{0.0f, 1.0f, 0.0f}));
}

// ---------------------------------------------------------------------------
// Light buffer packing (layout documented in RendererLighting.hpp).
// ---------------------------------------------------------------------------

std::vector<u8> PackLightBuffer(const std::vector<Light>& lights) {
	// Clamp to the capacity the scene block and shader actually provide:
	// more lights than kMaxLights must never grow the buffer past it.
	const std::size_t count = lights.size() < kMaxLights ? lights.size() : kMaxLights;
	std::vector<u8> bytes(kLightHeaderBytes + count * kLightRecordBytes, 0u);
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

	putU32(0, static_cast<u32>(count));
	for (std::size_t i = 0; i < count; ++i) {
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
// Scene uniform block (descriptor binding 1, std430) — what every lighting
// pass reads: the light records plus the two projections and the camera frame
// parameters the depth-based passes (GTAO) need to un-project.
// ---------------------------------------------------------------------------

std::vector<u8> PackSceneBuffer(const std::vector<Light>& lights, const Mat4& viewProj,
                                const Mat4& lightViewProj, const Vec4& camera,
                                const Vec4& viewDir) {
    std::vector<u8> bytes(kSceneBufferBytes, 0u);
    const std::vector<u8> lightBytes = PackLightBuffer(lights);
    std::memcpy(bytes.data(), lightBytes.data(), lightBytes.size());
    std::memcpy(bytes.data() + kSceneViewProjOffset, viewProj.m, sizeof(viewProj));
    std::memcpy(bytes.data() + kSceneLightViewProjOffset, lightViewProj.m, sizeof(lightViewProj));
    const f32 cameraData[4] = {camera.x, camera.y, camera.z, camera.w};
    const f32 dirData[4] = {viewDir.x, viewDir.y, viewDir.z, viewDir.w};
    std::memcpy(bytes.data() + kSceneCameraOffset, cameraData, sizeof(cameraData));
    std::memcpy(bytes.data() + kSceneViewDirOffset, dirData, sizeof(dirData));
    return bytes;
}

// ---------------------------------------------------------------------------
// GLSL sources (runtime-compiled to SPIR-V by ShaderCompiler).
//
// One VkDescriptorSet per pass (binding 0 shadow map, 1 scene block, 2 scene
// colour or depth, 3 AO) plus a 96-byte push range (material @0, pass params
// @32). The camera and sun projections arrive through the scene block, so the
// shadow pass and the main pass are two real passes over the same geometry.
// ---------------------------------------------------------------------------

std::string SceneBlockGLSL() {
    return "layout(set = 0, binding = 1) buffer SceneBlock {\n"
           "    uvec4 uCount;         // x = light count\n"
           "    vec4  uLights[24];    // up to 8 records of 3 vec4 (PackLightBuffer layout)\n"
           "    mat4  uViewProj;      // world -> clip, camera\n"
           "    mat4  uLightViewProj; // world -> clip, sun\n"
           "    vec4  uCamera;        // (ortho half size, near, far, texel size)\n"
           "    vec4  uViewDir;       // world-space direction towards the camera\n"
           "};\n";
}

std::string ShadowDepthVertexGLSL() {
    return R"GLSL(#version 450
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
)GLSL" + SceneBlockGLSL() + R"GLSL(
void main() {
    vec4 clip = uLightViewProj * vec4(aPos, 1.0);
    // The C++ projections are GL-style (clip z in [-1,1]); Vulkan's depth range
    // is [0,1], so remap before rasterisation writes the depth map.
    clip.z = clamp(clip.z * 0.5 + 0.5 * clip.w, 0.0, clip.w);
    gl_Position = clip;
}
)GLSL";
}

const char* ShadowDepthFragmentGLSL() {
    return R"GLSL(#version 450
// Depth-only subpass: no colour attachment, the depth map is the output.
void main() {}
)GLSL";
}

std::string LightingMainVertexGLSL() {
    return R"GLSL(#version 450
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
)GLSL" + SceneBlockGLSL() + R"GLSL(
layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec2 vUv;
layout(location = 3) out vec4 vShadowPos;

void main() {
    vec4 clip = uViewProj * vec4(aPos, 1.0);
    clip.z = clamp(clip.z * 0.5 + 0.5 * clip.w, 0.0, clip.w);
    gl_Position = clip;
    vWorldPos = aPos;
    vNormal = aNormal;
    vUv = aUv;
    vShadowPos = uLightViewProj * vec4(aPos, 1.0);
}
)GLSL";
}

std::string LightingMainFragmentGLSL() {
    return R"GLSL(#version 450
layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vUv;
layout(location = 3) in vec4 vShadowPos;

layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uShadowMap;
)GLSL" + SceneBlockGLSL() + R"GLSL(
layout(push_constant) uniform PushPBR {
    vec4 uAlbedo;
    vec4 uMaterial;   // x metallic, y roughness, z ao, w pad
    vec4 uPass;
} push;

const float PI = 3.141592653589793;

// 3x3 percentage-closer filtering against the sun's D32 depth map. The shadow
// pass ran through the same y-flipped viewport the main pass uses, so the
// light-space y maps to texel row 0 at +1.
float ShadowPCF() {
    vec3 p = vShadowPos.xyz / vShadowPos.w;
    vec2 uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        return 1.0;
    }
    float receiver = clamp(p.z * 0.5 + 0.5, 0.0, 1.0);
    ivec2 size = textureSize(uShadowMap, 0);
    ivec2 centre = ivec2(uv * vec2(size));
    float lit = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 t = clamp(centre + ivec2(x, y), ivec2(0), size - ivec2(1));
            float stored = texelFetch(uShadowMap, t, 0).r;
            lit += (receiver - 0.0045 > stored) ? 0.0 : 1.0;
        }
    }
    return lit / 9.0;
}

float DistributionGGX(float NoH, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float d = NoH * NoH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-7);
}

float GeometrySmith(float NoV, float NoL, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    float gv = NoV / (NoV * (1.0 - k) + k);
    float gl = NoL / (NoL * (1.0 - k) + k);
    return gv * gl;
}

vec3 FresnelSchlick(vec3 f0, float cosTheta) {
    return f0 + (vec3(1.0) - f0) * pow(1.0 - cosTheta, 5.0);
}

void main() {
    vec3 albedo = push.uAlbedo.rgb;
    float metallic = clamp(push.uMaterial.x, 0.0, 1.0);
    float roughness = clamp(push.uMaterial.y, 0.08, 1.0);

    vec3 N = normalize(vNormal);
    vec3 V = normalize(uViewDir.xyz);
    vec3 f0 = mix(vec3(0.04), albedo, metallic);

    vec3 radiance = vec3(0.0);
    int count = int(min(uCount.x, 8u));
    for (int i = 0; i < count; ++i) {
        vec4 posType = uLights[i * 3 + 0];
        vec4 dirIntensity = uLights[i * 3 + 1];
        vec4 colorRange = uLights[i * 3 + 2];

        vec3 L;
        vec3 lightColor;
        float atten = 1.0;
        float shadow = 1.0;
        if (posType.w > 0.5) {
            // Point light: inverse-ish falloff clipped at its range.
            vec3 toLight = posType.xyz - vWorldPos;
            float dist = max(length(toLight), 1e-4);
            L = toLight / dist;
            atten = clamp(1.0 - dist / max(colorRange.w, 1e-3), 0.0, 1.0);
            atten *= atten;
            lightColor = colorRange.rgb * dirIntensity.w * 4.0;
        } else {
            L = normalize(-dirIntensity.xyz);
            lightColor = colorRange.rgb * dirIntensity.w;
            shadow = ShadowPCF();
        }

        float NoL = max(dot(N, L), 0.0);
        if (NoL <= 0.0) {
            continue;
        }
        vec3 H = normalize(L + V);
        float NoV = max(dot(N, V), 1e-4);
        float NoH = max(dot(N, H), 0.0);
        float LoH = max(dot(L, H), 0.0);

        vec3 F = FresnelSchlick(f0, LoH);
        float D = DistributionGGX(NoH, roughness);
        float G = GeometrySmith(NoV, NoL, roughness);
        vec3 specular = (F * D * G) / (4.0 * NoV * NoL + 1e-5);
        vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
        radiance += (kD * albedo / PI + specular) * lightColor * NoL * atten * shadow;
    }

    // Hemisphere ambient IBL: unlit faces read as sky/ground bounce, not black.
    vec3 sky = vec3(0.26, 0.40, 0.62);
    vec3 ground = vec3(0.11, 0.10, 0.09);
    vec3 irradiance = mix(ground, sky, N.y * 0.5 + 0.5);
    vec3 ambient = albedo * irradiance * (1.0 - metallic * 0.6);

    oColor = vec4(radiance + ambient, 1.0);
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

std::string GTAOFragmentGLSL() {
    return R"GLSL(#version 450
// Grounded GTAO over the main pass's D32 depth attachment: view positions are
// un-projected from stored depth with the camera frame parameters from the
// scene block, so occlusion comes from real geometry, not scene luminance.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 2) uniform sampler2D uSceneDepth;
)GLSL" + SceneBlockGLSL() + R"GLSL(
layout(push_constant) uniform PushGTAO {
    vec4 uAlbedo;
    vec4 uMaterial;
    vec4 uPass;    // x radius (texels), y strength
} push;

const float PI = 3.141592653589793;

vec2 TexelRange() { return vec2(textureSize(uSceneDepth, 0)); }

vec3 ViewPos(ivec2 texel) {
    float d = texelFetch(uSceneDepth, texel, 0).r;
    vec2 uv = (vec2(texel) + 0.5) / TexelRange();
    float x = (uv.x * 2.0 - 1.0) * uCamera.x;
    float y = (1.0 - uv.y * 2.0) * uCamera.x;
    float z = -(uCamera.y + d * (uCamera.z - uCamera.y));
    return vec3(x, y, z);
}

void main() {
    ivec2 texel = ivec2(gl_FragCoord.xy);
    ivec2 maxTexel = ivec2(TexelRange()) - ivec2(1);
    float depth = texelFetch(uSceneDepth, texel, 0).r;
    if (depth >= 0.999) {
        oColor = vec4(1.0);   // sky: nothing to occlude
        return;
    }

    vec3 P = ViewPos(texel);
    vec3 Px = ViewPos(clamp(texel + ivec2(1, 0), ivec2(0), maxTexel));
    vec3 Py = ViewPos(clamp(texel + ivec2(0, 1), ivec2(0), maxTexel));
    vec3 N = normalize(cross(Px - P, Py - P));
    if (dot(N, -P) < 0.0) {
        N = -N;   // face the camera
    }

    const int kDirections = 8;
    const int kSteps = 5;
    float radius = max(push.uPass.x, 1.0);
    float strength = push.uPass.y;
    float sum = 0.0;
    for (int i = 0; i < kDirections; ++i) {
        float angle = float(i) * (PI / float(kDirections));
        vec2 dir = vec2(cos(angle), sin(angle));
        for (int j = 1; j <= kSteps; ++j) {
            ivec2 neighbour = clamp(texel + ivec2(dir * (float(j) * radius)), ivec2(0), maxTexel);
            vec3 S = ViewPos(neighbour);
            vec3 delta = S - P;
            float len = length(delta);
            if (len < 1e-4) {
                continue;
            }
            delta /= len;
            float occluded = max(0.0, dot(N, delta));
            sum += occluded * (1.0 - float(j) / float(kSteps + 1));
        }
    }

    float ao = 1.0 - clamp(sum / float(kDirections * kSteps) * strength * 2.0, 0.0, 1.0);
    oColor = vec4(vec3(ao), 1.0);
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
// HDR -> LDR: AO, bloom, ACES filmic tonemap and gamma into the RGBA8 target
// that ReadFramebuffer hands back.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 2) uniform sampler2D uSceneColor;
layout(set = 0, binding = 3) uniform sampler2D uAo;

layout(push_constant) uniform PushComposite {
    vec4 uAlbedo;
    vec4 uMaterial;
    vec4 uPass;    // y bloom strength, z exposure
} push;

vec3 ACESFilm(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    // vUv is bottom-origin (clip space); the attachments are stored top-origin,
    // so flip v once here and sample both inputs with the same coordinates.
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    vec3 hdr = texture(uSceneColor, uv).rgb;
    float ao = texture(uAo, uv).r;
    hdr *= mix(0.45, 1.0, ao);

    vec2 texel = 1.0 / vec2(textureSize(uSceneColor, 0));
    vec3 bloom = vec3(0.0);
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            vec3 c = texture(uSceneColor, uv + vec2(float(x), float(y)) * texel * 2.0).rgb;
            bloom += max(c - 0.8, vec3(0.0));
        }
    }
    bloom /= 25.0;
    hdr += bloom * push.uPass.y;

    hdr *= push.uPass.z;
    hdr = ACESFilm(hdr);
    hdr = pow(hdr, vec3(1.0 / 2.2));
    oColor = vec4(hdr, 1.0);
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
	main.clearColor = {0.10f, 0.18f, 0.30f, 1.0f}; // HDR sky background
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
