// tests/test_editor_model.cpp — headless unit tests for the EditorModel (M14).
//
// The model is pure C++ (no ImGui), so these run in the null build and pin the
// hierarchy / inspector / stats / selection logic the panels render.
//
// Note: Scene::CreateEntity gives every entity Name + Transform + Active by
// default, so the inspector shows 5 reflected fields (Name.value,
// Transform.position/rotation/scale, Active.enabled) for any valid entity.
#include "test_harness.hpp"

#include <banal/editor/EditorModel.hpp>

#include <banal/ecs/Components.hpp>
#include <banal/ecs/Entity.hpp>
#include <banal/ecs/Scene.hpp>

#include <memory>
#include <string>

using namespace banal;
using namespace banal::editor;
using namespace banal::ecs;

namespace {

std::unique_ptr<EditorModel> MakeModel(const char* name = "ModelScene") {
    auto scene = Ref<Scene>::Create(name);
    return std::make_unique<EditorModel>(scene);
}

// Extract the Name.value text from an inspector field list (empty if absent).
std::string NameValue(const std::vector<InspectorField>& fields) {
    for (const InspectorField& f : fields) {
        if (f.component == "Name" && f.field == "value") return f.text;
    }
    return "";
}

} // namespace

BS_TEST_CASE(EditorModelHierarchyEmptyForEmptyScene) {
    auto model = MakeModel();
    model->Update(0.0, 0);
    BS_CHECK(model->Hierarchy().empty());
    BS_CHECK(model->Stats().entityCount == 0);
}

BS_TEST_CASE(EditorModelHierarchyShowsTreeWithDepth) {
    auto model = MakeModel();
    auto& surface = model->Surface();
    BS_CHECK(surface.CreateEntity("Root") == CommandError::None);
    Entity root = surface.Scene().GetEntities()[0];
    BS_CHECK(surface.CreateEntity("Child") == CommandError::None);
    Entity child = surface.Scene().GetEntities().back();
    BS_CHECK(surface.SetParent(child, root) == CommandError::None);

    model->Update(0.0, 0);
    const auto& h = model->Hierarchy();
    BS_CHECK(h.size() == 2);
    BS_CHECK(h[0].entity == root);
    BS_CHECK(h[0].depth == 0);
    BS_CHECK(h[0].name == "Root");
    BS_CHECK(h[1].entity == child);
    BS_CHECK(h[1].depth == 1);
    BS_CHECK(h[1].name == "Child");
}

BS_TEST_CASE(EditorModelHierarchyDeterministicOrder) {
    auto model = MakeModel();
    auto& surface = model->Surface();
    BS_CHECK(surface.CreateEntity("A") == CommandError::None);
    BS_CHECK(surface.CreateEntity("B") == CommandError::None);
    BS_CHECK(surface.CreateEntity("C") == CommandError::None);

    model->Update(0.0, 0);
    const auto& h = model->Hierarchy();
    BS_CHECK(h.size() == 3);
    BS_CHECK(h[0].name == "A");
    BS_CHECK(h[1].name == "B");
    BS_CHECK(h[2].name == "C");
}

BS_TEST_CASE(EditorModelInspectorShowsTransformFields) {
    auto model = MakeModel();
    auto& surface = model->Surface();
    BS_CHECK(surface.CreateEntity("Node") == CommandError::None);
    Entity node = surface.Scene().GetEntities()[0];
    BS_CHECK(model->Select(node) == CommandError::None);

    model->Update(0.0, 0);
    const auto& fields = model->Inspector();
    // Name.value + Transform.position/rotation/scale + Active.enabled.
    BS_CHECK(fields.size() == 5);
    bool hasPos = false, hasRot = false, hasScale = false;
    for (const InspectorField& f : fields) {
        const bool known = (f.component == "Transform") || (f.component == "Name") || (f.component == "Active");
        BS_CHECK(known);
        if (f.component == "Transform") {
            if (f.field == "position") hasPos = true;
            if (f.field == "rotation") hasRot = true;
            if (f.field == "scale") hasScale = true;
        }
        BS_CHECK(!f.text.empty());  // serialized value renders as non-empty text
    }
    const bool allFields = hasPos && hasRot && hasScale;
    BS_CHECK(allFields);
}

BS_TEST_CASE(EditorModelInspectorEmptyWhenNothingSelected) {
    auto model = MakeModel();
    auto& surface = model->Surface();
    BS_CHECK(surface.CreateEntity("Plain") == CommandError::None);
    // No selection and no focus -> the inspector has nothing to show.
    model->Update(0.0, 0);
    BS_CHECK(model->Inspector().empty());
}

BS_TEST_CASE(EditorModelFocusDrivesInspector) {
    auto model = MakeModel();
    auto& surface = model->Surface();
    BS_CHECK(surface.CreateEntity("Alpha") == CommandError::None);
    Entity alpha = surface.Scene().GetEntities()[0];
    BS_CHECK(surface.CreateEntity("Beta") == CommandError::None);
    Entity beta = surface.Scene().GetEntities().back();

    // Focus Alpha -> inspector reflects Alpha's fields.
    BS_CHECK(model->Focus(alpha) == CommandError::None);
    model->Update(0.0, 0);
    std::string alphaName = NameValue(model->Inspector());
    BS_CHECK(!alphaName.empty());

    // Focus Beta -> inspector reflects Beta's fields instead.
    BS_CHECK(model->Focus(beta) == CommandError::None);
    model->Update(0.0, 0);
    std::string betaName = NameValue(model->Inspector());
    BS_CHECK(!betaName.empty());

    // The source entity changed, proving focus drives the inspector.
    BS_CHECK(alphaName != betaName);
}

BS_TEST_CASE(EditorModelSelectionSelectDeselect) {
    auto model = MakeModel();
    auto& surface = model->Surface();
    BS_CHECK(surface.CreateEntity("E") == CommandError::None);
    Entity e = surface.Scene().GetEntities()[0];

    BS_CHECK(model->SelectedCount() == 0);
    BS_CHECK(model->IsSelected(e) == false);

    BS_CHECK(model->Select(e) == CommandError::None);
    BS_CHECK(model->SelectedCount() == 1);
    BS_CHECK(model->IsSelected(e));

    BS_CHECK(model->Deselect(e) == CommandError::None);
    BS_CHECK(model->SelectedCount() == 0);
    BS_CHECK(model->IsSelected(e) == false);
}

BS_TEST_CASE(EditorModelSelectDeadEntityFails) {
    auto model = MakeModel();
    BS_CHECK(model->SelectedCount() == 0);
    BS_CHECK(model->Select(Entity{}) != CommandError::None);
    BS_CHECK(model->SelectedCount() == 0);  // nothing added
}

BS_TEST_CASE(EditorModelStatsTrackCounts) {
    auto model = MakeModel();
    auto& surface = model->Surface();
    BS_CHECK(surface.CreateEntity("E") == CommandError::None);
    Entity e = surface.Scene().GetEntities()[0];
    BS_CHECK(model->Select(e) == CommandError::None);
    model->Update(0.016, 5);

    // Isolate the console stat: clear, log once, refresh, then assert.
    surface.Console().Clear();
    surface.Console().Log(LogLevel::Info, "hi");
    model->Update(0.016, 6);

    const EditorStats& s = model->Stats();
    BS_CHECK(s.frameTimeMs == 0.016);
    BS_CHECK(s.frameCount == 6);
    BS_CHECK(s.entityCount == 1);
    BS_CHECK(s.selectedCount == 1);
    BS_CHECK(s.consoleCount == 1);
}
