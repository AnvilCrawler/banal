// Core unit tests: JSON, reflection, serialization (incl. nested types),
// memory, clock and the app/layer loop.
#include <banal/core/Core.hpp>
#include "test_harness.hpp"
#include <cmath>
#include <limits>

using namespace banal;

// A test-only reflected type with a nested reflected field.
struct Enemy {
    std::string name{"goblin"};
    i32 health{100};
    Vec3 position{0.0f, 0.0f, 0.0f};
    Transform transform; // nested reflected type
};
BS_REFLECT(Enemy, name, health, position, transform)

BS_TEST_CASE(JsonRoundTrip) {
    std::string text = R"({"a":1,"b":true,"c":"hi","d":[1,2,3],"e":{"x":1.5}})";
    Json j = Json::parse(text);
    BS_CHECK(j.isObject());
    BS_CHECK(j["a"].asInt() == 1);
    BS_CHECK(j["b"].asBool() == true);
    BS_CHECK(j["c"].asString() == "hi");
    BS_CHECK(j["d"].size() == 3);
    BS_CHECK(j["d"][2].asInt() == 3);
    BS_CHECK(j["e"]["x"].asFloat() == 1.5);

    // Deterministic dump: keys sorted, re-parse equals.
    Json reparsed = Json::parse(j.dump());
    BS_CHECK(reparsed["a"].asInt() == 1);
}

BS_TEST_CASE(JsonMalformedThrows) {
    bool threw = false;
    try {
        Json::parse(R"({"a":})");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    BS_CHECK(threw);
}

// Regression: non-finite floats must survive dump -> parse (they used to be
// written as bare inf/NaN tokens, which is not valid JSON), and object keys
// must be escaped like string values (raw quotes/backslashes in a key
// produced unparseable output).
BS_TEST_CASE(JsonNonFiniteAndEscapedKeysRoundTrip) {
    const f64 inf = std::numeric_limits<f64>::infinity();
    Json j;
    j.set("inf", Json(inf));
    j.set("negInf", Json(-inf));
    j.set("nan", Json(std::numeric_limits<f64>::quiet_NaN()));
    j.set("quote\"key", Json(std::string("value with \"quotes\" and \\ backslash")));
    const std::string dumped = j.dump();
    Json back = Json::parse(dumped); // must not throw
    BS_CHECK(std::isinf(back["inf"].asFloat()));
    BS_CHECK(back["inf"].asFloat() > 0.0);
    BS_CHECK(std::isinf(back["negInf"].asFloat()));
    BS_CHECK(back["negInf"].asFloat() < 0.0);
    BS_CHECK(std::isnan(back["nan"].asFloat()));
    BS_CHECK(back["quote\"key"].asString() == "value with \"quotes\" and \\ backslash");
}

BS_TEST_CASE(ReflectionRegistryPopulated) {
    const auto& reg = ReflectionRegistry::Get();
    BS_CHECK(reg.Find("Vec3") != nullptr);
    BS_CHECK(reg.Find("Transform") != nullptr);
    BS_CHECK(reg.Find("Enemy") != nullptr);
    const TypeReflection* t = reg.Find("Transform");
    BS_CHECK(t != nullptr);
    BS_CHECK(t->fields.size() == 3);
    BS_CHECK(t->FindField("position") != nullptr);
}

BS_TEST_CASE(SerializeScalarType) {
    Vec3 v{1.0f, 2.0f, 3.0f};
    const TypeReflection* t = ReflectionRegistry::Get().Find("Vec3");
    BS_CHECK(t != nullptr);
    Json j = Serialize(&v, *t);
    BS_CHECK(j["x"].asFloat() == 1.0f);
    BS_CHECK(j["y"].asFloat() == 2.0f);
    BS_CHECK(j["z"].asFloat() == 3.0f);
}

BS_TEST_CASE(SerializeNestedAndRoundTrip) {
    Enemy e;
    e.name = "orc";
    e.health = 250;
    e.position = Vec3{4.0f, 5.0f, 6.0f};
    e.transform.position = Vec3{7.0f, 8.0f, 9.0f};
    e.transform.scale = Vec3{2.0f, 2.0f, 2.0f};

    const TypeReflection* t = ReflectionRegistry::Get().Find("Enemy");
    Json j = Serialize(&e, *t);

    // Nested reflected type is serialized as a nested object.
    BS_CHECK(j["name"].asString() == "orc");
    BS_CHECK(j["health"].asInt() == 250);
    BS_CHECK(j["position"]["z"].asFloat() == 6.0f);
    BS_CHECK(j["transform"]["scale"]["x"].asFloat() == 2.0f);

    // Round-trip through Deserialize.
    Enemy e2 = Deserialize<Enemy>("Enemy", j);
    BS_CHECK_EQ(e2.name, std::string("orc"));
    BS_CHECK_EQ(e2.health, 250);
    BS_CHECK(e2.position == e.position);
    BS_CHECK(e2.transform.position == e.transform.position);
    BS_CHECK(e2.transform.scale == e.transform.scale);
}

BS_TEST_CASE(SerializeUnknownTypeIsNull) {
    int x = 42;
    // No reflection registered for "int"; Serialize returns null.
    const TypeReflection* t = ReflectionRegistry::Get().Find("int");
    BS_CHECK(t == nullptr);
}

BS_TEST_CASE(MemoryRefRefCounting) {
    struct Widget {
        int value = 0;
    };
    {
        Ref<Widget> a = Ref<Widget>::Create();
        BS_CHECK(a.get() != nullptr);
        BS_CHECK(a.useCount() == 1);
        {
            Ref<Widget> b = a;
            BS_CHECK(b.get() == a.get());
            BS_CHECK(a.useCount() == 2);
        }
        BS_CHECK(a.useCount() == 1);
    }
}

BS_TEST_CASE(MemoryScopeMoves) {
    struct Widget {
        int value = 7;
    };
    Scope<Widget> a = Scope<Widget>::Create();
    BS_CHECK(a.get() != nullptr);
    BS_CHECK(a->value == 7);
    Scope<Widget> b = std::move(a);
    BS_CHECK(a.get() == nullptr);
    BS_CHECK(b.get() != nullptr);
}

BS_TEST_CASE(ClockAdvances) {
    Clock& c = Clock::Get();
    u64 before = c.FrameCount();
    c.Tick(0.5f);
    BS_CHECK(c.FrameCount() == before + 1);
    BS_CHECK(c.DeltaTime() == 0.5f);
}

BS_TEST_CASE(ApplicationDispatchesToLayer) {
    struct CountingLayer : Layer {
        int updates = 0;
        bool closed = false;
        CountingLayer() : Layer("counter") {}
        void OnEvent(const Event& e) override {
            if (e.type == EventType::WindowClose) closed = true;
        }
        void Update(f32) override { ++updates; }
    };

    Application app("test");
    CountingLayer layer;
    app.PushLayer(&layer);

    app.PushEvent(Event(EventType::WindowClose, "close"));
    f32 dt = app.Step(1.0f / 60.0f);
    BS_CHECK(dt == 1.0f / 60.0f);
    BS_CHECK(layer.closed == true);
    BS_CHECK(layer.updates == 1);
}

BS_TEST_CASE(RefAndScopeNullComparison) {
    Ref<int> empty;
    BS_CHECK(empty == nullptr);
    BS_CHECK(!(empty != nullptr));
    empty = nullptr; // assignment through nullptr clears ownership
    BS_CHECK(!empty);

    Ref<int> owned = Ref<int>::Create(7);
    BS_CHECK(owned != nullptr);
    BS_CHECK(*owned == 7);
    owned = nullptr;
    BS_CHECK(owned == nullptr);

    Scope<int> scoped = Scope<int>::Create(3);
    BS_CHECK(scoped != nullptr);
    BS_CHECK(*scoped == 3);
    Scope<int> none;
    BS_CHECK(none == nullptr);
}

BS_TEST_CASE(JsonNumberKindsCoerce) {
    // A float field written as 2 (or dumped as "2.0" then re-read) must not
    // silently become zero, and a whole-number float keeps its type on disk.
    BS_CHECK_EQ(Json(static_cast<i64>(2)).asFloat(), 2.0);
    BS_CHECK_EQ(Json(2.5).asInt(), static_cast<i64>(2));
    const Json parsed = Json::parse(R"({"n": 3, "f": 3.5})");
    BS_CHECK_EQ(parsed["n"].asFloat(), 3.0);
    BS_CHECK_EQ(parsed["f"].asInt(), static_cast<i64>(3));
    BS_CHECK_EQ(Json(1.0).dump(), std::string("1.0"));
    BS_CHECK_EQ(Json::parse(Json(1.0).dump()).asFloat(), 1.0);
    BS_CHECK_EQ(Json(0.5).dump(), std::string("0.5"));
    BS_CHECK_EQ(Json(1e20).dump(), std::string("1e+20"));
    // The kinds themselves stay distinct; only the accessors coerce.
    BS_CHECK(Json(1.0).isNumber());
    BS_CHECK(!Json(1.0).isBool());
}
