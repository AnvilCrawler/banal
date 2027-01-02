#define GLFW_INCLUDE_NONE
#include <Jolt/Jolt.h>
#include <GLFW/glfw3.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/Memory.h>
#include <Jolt/RegisterTypes.h>
#include <cgltf.h>
#include <doctest.h>
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <meshoptimizer.h>
#include <mikktspace.h>
#include <miniaudio.h>
#include <nlohmann/json.hpp>
#include <nvrhi/nvrhi.h>
#include <sol/sol.hpp>
#include <spdlog/sinks/null_sink.h>
#include <spdlog/spdlog.h>
#include <stb_image.h>
#include <tinyexr.h>
#include <xxhash.h>
#include <zstd.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

static constexpr std::string_view TestDataDirectory = BS_TEST_DATA_DIR;

// A unit quad in the XY plane with matching texture coordinates, as two triangles.
struct Quad
{
	std::array<glm::vec3, 4> Positions = { glm::vec3(0, 0, 0), glm::vec3(1, 0, 0), glm::vec3(1, 1, 0), glm::vec3(0, 1, 0) };
	std::array<uint32_t, 6> Indices = { 0, 1, 2, 0, 2, 3 };
	std::array<glm::vec3, 6> Tangents = {};
};

static size_t GetCorner(int face, int vertex)
{
	return static_cast<size_t>(face) * 3 + static_cast<size_t>(vertex);
}

static Quad& GetQuad(const SMikkTSpaceContext* context)
{
	return *static_cast<Quad*>(context->m_pUserData);
}

static const glm::vec3& GetPosition(const SMikkTSpaceContext* context, int face, int vertex)
{
	const Quad& quad = GetQuad(context);
	return quad.Positions[quad.Indices[GetCorner(face, vertex)]];
}

static bool GenerateTangents(Quad& quad)
{
	SMikkTSpaceInterface callbacks = {};
	callbacks.m_getNumFaces = [](const SMikkTSpaceContext*) { return 2; };
	callbacks.m_getNumVerticesOfFace = [](const SMikkTSpaceContext*, int) { return 3; };
	callbacks.m_getPosition = [](const SMikkTSpaceContext* context, float* outPosition, int face, int vertex)
	{
		const glm::vec3& position = GetPosition(context, face, vertex);
		outPosition[0] = position.x;
		outPosition[1] = position.y;
		outPosition[2] = position.z;
	};
	callbacks.m_getNormal = [](const SMikkTSpaceContext*, float* outNormal, int, int)
	{
		outNormal[0] = 0.0f;
		outNormal[1] = 0.0f;
		outNormal[2] = 1.0f;
	};
	callbacks.m_getTexCoord = [](const SMikkTSpaceContext* context, float* outTexCoord, int face, int vertex)
	{
		const glm::vec3& position = GetPosition(context, face, vertex);
		outTexCoord[0] = position.x;
		outTexCoord[1] = position.y;
	};
	callbacks.m_setTSpaceBasic = [](const SMikkTSpaceContext* context, const float* tangent, float, int face, int vertex)
	{ GetQuad(context).Tangents[GetCorner(face, vertex)] = glm::vec3(tangent[0], tangent[1], tangent[2]); };

	SMikkTSpaceContext context = {};
	context.m_pInterface = &callbacks;
	context.m_pUserData = &quad;
	return genTangSpaceDefault(&context) != 0;
}

TEST_SUITE("Unit")
{
	TEST_CASE("Build: every dependency links")
	{
		SUBCASE("GLFW")
		{
			int major = 0;
			int minor = 0;
			int revision = 0;
			glfwGetVersion(&major, &minor, &revision);
			CHECK(major == 3);
			CHECK(minor == 5);
			CHECK(revision == 1);
		}
		SUBCASE("glm")
		{
			CHECK(glm::dot(glm::vec3(1, 2, 3), glm::vec3(4, 5, 6)) == doctest::Approx(32.0f));
		}
		SUBCASE("EnTT")
		{
			entt::registry registry;
			const entt::entity entity = registry.create();
			CHECK(registry.valid(entity));
			registry.destroy(entity);
			CHECK_FALSE(registry.valid(entity));
		}
		SUBCASE("Jolt")
		{
			JPH::RegisterDefaultAllocator();
			const auto factory = std::make_unique<JPH::Factory>();
			JPH::Factory::sInstance = factory.get();
			JPH::RegisterTypes();
			CHECK(JPH::Factory::sInstance->Find("BoxShapeSettings") != nullptr);
			JPH::UnregisterTypes();
			JPH::Factory::sInstance = nullptr;
		}
		SUBCASE("Lua")
		{
			lua_State* state = luaL_newstate();
			REQUIRE(state != nullptr);
			CHECK(lua_version(state) == LUA_VERSION_NUM);
			CHECK(std::string_view(LUA_RELEASE) == "Lua 5.4.9");
			lua_close(state);
		}
		SUBCASE("sol2")
		{
			sol::state lua;
			CHECK(lua.safe_script("return 6 * 7").get<int>() == 42);

			// Lua is compiled as C++: an error must unwind through the destructors of the frames it leaves.
			bool destroyed = false;
			lua.set_function("fail",
				[&destroyed](sol::this_state state)
				{
					const std::shared_ptr<bool> guard(&destroyed, [](bool* flag) { *flag = true; });
					luaL_error(state, "expected");
				});
			CHECK_FALSE(lua.safe_script("fail()", sol::script_pass_on_error).valid());
			CHECK(destroyed);
		}
		SUBCASE("miniaudio")
		{
			CHECK(std::string_view(ma_version_string()) == "0.11.26");
		}
		SUBCASE("spdlog")
		{
			spdlog::logger logger("test", std::make_shared<spdlog::sinks::null_sink_mt>());
			logger.info("value {}", 1);
			CHECK(logger.name() == "test");
		}
		SUBCASE("nlohmann/json")
		{
			CHECK(nlohmann::json::parse(R"({ "Value": 3 })").at("Value").get<int>() == 3);
		}
		SUBCASE("cgltf")
		{
			const std::string path = std::string(TestDataDirectory) + "/glTF/Box/Box.glb";
			const cgltf_options options = {};
			cgltf_data* data = nullptr;
			REQUIRE(cgltf_parse_file(&options, path.c_str(), &data) == cgltf_result_success);
			CHECK(data->meshes_count == 1);
			cgltf_free(data);
		}
		SUBCASE("stb_image")
		{
			const std::string path = std::string(TestDataDirectory) + "/Textures/Checker_256.png";
			int width = 0;
			int height = 0;
			int channels = 0;
			REQUIRE(stbi_info(path.c_str(), &width, &height, &channels) == 1);
			CHECK(width == 256);
			CHECK(height == 256);
			CHECK(channels == 4);
		}
		SUBCASE("tinyexr")
		{
			constexpr std::array<unsigned char, 8> notAnExr = {};
			EXRVersion version = {};
			CHECK(ParseEXRVersionFromMemory(&version, notAnExr.data(), notAnExr.size()) == TINYEXR_ERROR_INVALID_MAGIC_NUMBER);
		}
		SUBCASE("zstd")
		{
			CHECK(ZSTD_versionNumber() == 10600);
		}
		SUBCASE("xxHash")
		{
			CHECK(XXH_versionNumber() == 804);
		}
		SUBCASE("meshoptimizer")
		{
			const Quad quad;
			std::array<uint32_t, 6> optimized = {};
			meshopt_optimizeVertexCache(optimized.data(), quad.Indices.data(), quad.Indices.size(), quad.Positions.size());
			const meshopt_VertexCacheStatistics statistics =
				meshopt_analyzeVertexCache(optimized.data(), optimized.size(), quad.Positions.size(), 16, 0, 0);
			CHECK(statistics.vertices_transformed == 4);
		}
		SUBCASE("MikkTSpace")
		{
			Quad quad;
			REQUIRE(GenerateTangents(quad));
			for (const glm::vec3& tangent : quad.Tangents)
			{
				CHECK(glm::distance(tangent, glm::vec3(1, 0, 0)) < 1e-5f);
			}
		}
		SUBCASE("NVRHI")
		{
			const nvrhi::FormatInfo& format = nvrhi::getFormatInfo(nvrhi::Format::RGBA8_UNORM);
			CHECK(format.bytesPerBlock == 4);
			CHECK(format.hasAlpha);
		}
	}
}
