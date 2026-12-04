// Windows headers first, as in test_plugin_host_api.cpp.
#include "slic3r/win_platform.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <cereal/archives/binary.hpp>

#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "slic3r/GUI/PartPlate.hpp"

using namespace Slic3r;
using namespace Slic3r::GUI;
using Catch::Matchers::WithinAbs;

namespace {

constexpr int    project_size = 350;
constexpr double gap          = 0.2; // LOGICAL_PART_PLATE_GAP

Pointfs square(double size) { return {Vec2d(0., 0.), Vec2d(size, 0.), Vec2d(size, size), Vec2d(0., size)}; }

// Plate list without Plater, like the CLI.
struct PlateFixture
{
    Model         model;
    GUI::PartPlateList plates{project_size, project_size, 300., nullptr, &model, ptFFF};

    explicit PlateFixture(int count)
    {
        plates.set_shapes(square(project_size), {}, {}, {}, {}, {}, 0.f, 0.f);
        for (int i = 1; i < count; ++i)
            plates.create_plate();
        plates.find_or_add_printer_slot("Voron 0.2");
        plates.find_or_add_printer_slot("Trident");
    }

    Vec2d origin(int index) { return plates.get_plate(index)->get_origin().head<2>(); }
};

void check_size(const PartPlate* plate, double width, double depth)
{
    CHECK_THAT(plate->get_size().x(), WithinAbs(width, 1e-6));
    CHECK_THAT(plate->get_size().y(), WithinAbs(depth, 1e-6));
}

void check_points(const Pointfs& actual, const Pointfs& expected)
{
    REQUIRE(actual.size() == expected.size());
    for (size_t i = 0; i < actual.size(); ++i) {
        CHECK_THAT(actual[i].x(), WithinAbs(expected[i].x(), 1e-9));
        CHECK_THAT(actual[i].y(), WithinAbs(expected[i].y(), 1e-9));
    }
}

PlatePrinterBed small_bed(int slot)
{
    PlatePrinterBed bed;
    bed.slot   = slot;
    bed.shape  = square(120.);
    bed.height = 115.;
    return bed;
}

} // namespace

TEST_CASE("Without own beds plates keep the legacy grid", "[PartPlateRows]")
{
    PlateFixture f(3);
    const double stride = project_size * (1. + gap);
    // Three plates use two columns.
    CHECK_THAT(f.origin(1).x(), WithinAbs(stride, 1e-6));
    CHECK_THAT(f.origin(1).y(), WithinAbs(0., 1e-6));
    CHECK_THAT(f.origin(2).x(), WithinAbs(0., 1e-6));
    CHECK_THAT(f.origin(2).y(), WithinAbs(-stride, 1e-6));
    CHECK_FALSE(f.plates.has_printer_beds());
}

TEST_CASE("A plate with its own bed moves to its printer row", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    CHECK(f.plates.has_printer_beds());

    // Project printer row: plates 0 and 2.
    CHECK_THAT(f.origin(0).x(), WithinAbs(0., 1e-6));
    CHECK_THAT(f.origin(2).x(), WithinAbs(project_size * (1. + gap), 1e-6));
    CHECK_THAT(f.origin(2).y(), WithinAbs(0., 1e-6));
    // Small printer row below it.
    CHECK_THAT(f.origin(1).x(), WithinAbs(0., 1e-6));
    CHECK_THAT(f.origin(1).y(), WithinAbs(-(120. + gap * project_size), 1e-6));

    const PartPlate* own = f.plates.get_plate(1);
    check_size(own, 120., 120.);
    check_size(f.plates.get_plate(0), project_size, project_size);
}

TEST_CASE("Objects move with their plate into the row layout", "[PartPlateRows]")
{
    PlateFixture f(3);
    ModelObject* object = f.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    const Vec2d    before   = f.origin(2) + Vec2d(100., 100.);
    instance->set_offset(Vec3d(before.x(), before.y(), 10.));
    f.plates.reload_all_objects();
    REQUIRE(f.plates.get_plate(2)->contain_instance(0, 0));

    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    const Vec2d after = instance->get_offset().head<2>();
    CHECK_THAT(after.x(), WithinAbs(f.origin(2).x() + 100., 1e-6));
    CHECK_THAT(after.y(), WithinAbs(f.origin(2).y() + 100., 1e-6));
    CHECK(f.plates.get_plate(2)->contain_instance(0, 0));
}

TEST_CASE("Clearing the last own bed restores the legacy grid", "[PartPlateRows]")
{
    PlateFixture f(3);
    const Vec2d legacy = f.origin(2);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    REQUIRE(f.plates.set_plate_printer_bed(1, PlatePrinterBed{}));
    CHECK_FALSE(f.plates.has_printer_beds());
    CHECK_THAT(f.origin(2).x(), WithinAbs(legacy.x(), 1e-6));
    CHECK_THAT(f.origin(2).y(), WithinAbs(legacy.y(), 1e-6));
    check_size(f.plates.get_plate(1), project_size, project_size);
}

TEST_CASE("A new plate joins the project printer row", "[PartPlateRows]")
{
    PlateFixture f(2);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    const int index = f.plates.create_plate();
    REQUIRE(index == 2);
    CHECK_THAT(f.origin(2).x(), WithinAbs(project_size * (1. + gap), 1e-6));
    CHECK_THAT(f.origin(2).y(), WithinAbs(0., 1e-6));
}

TEST_CASE("Removing a printer closes its row", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    REQUIRE(f.plates.set_plate_printer_bed(2, small_bed(1)));
    REQUIRE(f.plates.clear_slot_printer_beds(0));
    REQUIRE(f.plates.get_plate_count() == 3);
    // Plate 2's printer now has the second row.
    CHECK_THAT(f.origin(2).x(), WithinAbs(0., 1e-6));
    CHECK_THAT(f.origin(2).y(), WithinAbs(-(120. + gap * project_size), 1e-6));
}

TEST_CASE("A printer's last plate cannot be deleted", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    CHECK_FALSE(f.plates.can_delete_plate(1));
    CHECK(f.plates.delete_plate(1) == -1);
    REQUIRE(f.plates.get_plate_count() == 3);
    CHECK(f.plates.get_plate(1)->printer_bed().slot == 0);

    // The project printer has two plates.
    CHECK(f.plates.can_delete_plate(2));
    CHECK(f.plates.delete_plate(2) == 0);
    REQUIRE(f.plates.get_plate_count() == 2);
    CHECK_FALSE(f.plates.can_delete_plate(0));
    CHECK(f.plates.delete_plate(0) == -1);

    const int invalid = GENERATE(-1, 2, 9);
    CHECK_FALSE(f.plates.can_delete_plate(invalid));
}

TEST_CASE("Without own printers only the single plate is kept", "[PartPlateRows]")
{
    PlateFixture one(1);
    CHECK_FALSE(one.plates.can_delete_plate(0));
    PlateFixture two(2);
    CHECK(two.plates.can_delete_plate(0));
    CHECK(two.plates.can_delete_plate(1));
}

TEST_CASE("Invalid own beds are rejected and change nothing", "[PartPlateRows]")
{
    PlateFixture f(2);
    const double nan = std::numeric_limits<double>::quiet_NaN();

    CHECK_FALSE(f.plates.set_plate_printer_bed(-1, small_bed(0)));
    CHECK_FALSE(f.plates.set_plate_printer_bed(2, small_bed(0)));

    PlatePrinterBed bed = small_bed(0);
    const int       variant = GENERATE(0, 1, 2, 3, 4);
    switch (variant) {
    case 0: bed.shape.resize(2); break;
    case 1: bed.shape[2] = Vec2d(nan, 10.); break;
    case 2: bed.height = 0.; break;
    case 3: bed.height = nan; break;
    case 4: bed.shape = {Vec2d(0., 0.), Vec2d(0.5, 0.), Vec2d(0.5, 100.)}; break;
    }
    CHECK_FALSE(f.plates.set_plate_printer_bed(1, bed));
    CHECK_FALSE(f.plates.has_printer_beds());
    CHECK_THAT(f.origin(1).x(), WithinAbs(project_size * (1. + gap), 1e-6));
}

TEST_CASE("Printer slots are found by printer name", "[PartPlateRows]")
{
    PlateFixture f(1);
    CHECK(f.plates.find_or_add_printer_slot("Voron 0.2") == 0);
    CHECK(f.plates.find_or_add_printer_slot("Trident") == 1);
    CHECK(f.plates.find_or_add_printer_slot("Voron 2.4") == 2);
    CHECK(f.plates.printer_slots().size() == 3);
    CHECK(f.plates.find_or_add_printer_slot("") == -1);
    CHECK(f.plates.printer_slots().size() == 3);
}

TEST_CASE("Slot -1 is the project printer", "[PartPlateRows]")
{
    PlateFixture f(1);
    REQUIRE(f.plates.printer_slot(-1) != nullptr);
    f.plates.printer_slot(-1)->printer = "Voron 2.4";
    CHECK(f.plates.printer_slot(-1)->printer == "Voron 2.4");
    CHECK(f.plates.printer_slot(0)->printer == "Voron 0.2");
    CHECK(f.plates.printer_slot(2) == nullptr);
    CHECK(f.plates.printer_slot(-2) == nullptr);
}

TEST_CASE("A plate cannot use a slot that does not exist", "[PartPlateRows]")
{
    PlateFixture f(2);
    CHECK_FALSE(f.plates.set_plate_printer_bed(1, small_bed(2)));
    CHECK_FALSE(f.plates.has_printer_beds());
}

TEST_CASE("A slot's new bed reaches all its plates", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    REQUIRE(f.plates.set_plate_printer_bed(2, small_bed(0)));

    PlatePrinterBed bigger = small_bed(5); // slot is taken from the call
    bigger.shape           = square(180.);
    bigger.height          = 170.;
    REQUIRE(f.plates.set_slot_printer_bed(0, bigger));

    for (int i : {1, 2}) {
        check_size(f.plates.get_plate(i), 180., 180.);
        CHECK(f.plates.get_plate(i)->printer_bed().slot == 0);
        CHECK_THAT(f.plates.get_plate(i)->printer_bed().height, WithinAbs(170., 1e-9));
    }
    check_size(f.plates.get_plate(0), project_size, project_size);
    CHECK_THAT(f.origin(2).x(), WithinAbs(180. * (1. + gap), 1e-6));
}

TEST_CASE("Invalid slot beds are rejected", "[PartPlateRows]")
{
    PlateFixture f(2);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    PlatePrinterBed bad = small_bed(0);
    bad.height          = -5.;
    CHECK_FALSE(f.plates.set_slot_printer_bed(0, bad));
    CHECK_FALSE(f.plates.set_slot_printer_bed(-1, small_bed(0)));
    CHECK_FALSE(f.plates.set_slot_printer_bed(7, small_bed(0)));
    check_size(f.plates.get_plate(1), 120., 120.);
}

TEST_CASE("Resetting the plates keeps printer slots for undo", "[PartPlateRows]")
{
    PlateFixture f(2);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    f.plates.printer_slot(-1)->printer = "Voron 2.4";
    f.plates.reset(true);
    CHECK_FALSE(f.plates.has_printer_beds());
    CHECK(f.plates.printer_slots().size() == 2);
    CHECK(f.plates.printer_slot(-1)->printer == "Voron 2.4");
}

TEST_CASE("Clearing printer slots forgets them", "[PartPlateRows]")
{
    PlateFixture f(2);
    f.plates.printer_slot(-1)->printer = "Voron 2.4";
    f.plates.clear_printer_slots();
    CHECK(f.plates.printer_slots().empty());
    CHECK(f.plates.printer_slot(-1)->printer.empty());
    CHECK(f.plates.printer_slot(0) == nullptr);
}

TEST_CASE("A plate's own bed survives an undo snapshot round trip", "[PartPlateRows]")
{
    PlatePrinterBed bed = small_bed(1);
    bed.exclude_areas   = square(10.);
    bed.height_to_lid   = 20.f;
    std::stringstream data;
    {
        cereal::BinaryOutputArchive out(data);
        out(bed);
    }
    PlatePrinterBed loaded;
    {
        cereal::BinaryInputArchive in(data);
        in(loaded);
    }
    CHECK(loaded.slot == 1);
    check_points(loaded.shape, bed.shape);
    check_points(loaded.exclude_areas, bed.exclude_areas);
    CHECK_THAT(loaded.height, WithinAbs(115., 1e-9));
    CHECK_THAT(loaded.height_to_lid, WithinAbs(20., 1e-6));
}

TEST_CASE("Reapplying a slot's unchanged bed keeps slice results", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    for (int i = 0; i < 3; ++i)
        f.plates.get_plate(i)->update_slice_result_valid_state(true);

    REQUIRE(f.plates.set_slot_printer_bed(0, small_bed(0)));
    for (int i = 0; i < 3; ++i)
        CHECK(f.plates.get_plate(i)->is_slice_result_valid());

    PlatePrinterBed clearance = small_bed(0);
    clearance.height_to_lid   = 30.f;
    clearance.exclude_areas   = square(5.);
    REQUIRE(f.plates.set_slot_printer_bed(0, clearance));
    CHECK(f.plates.get_plate(1)->is_slice_result_valid());
    CHECK_THAT(f.plates.get_plate(1)->printer_bed().height_to_lid, WithinAbs(30., 1e-6));

    PlatePrinterBed taller = small_bed(0);
    taller.height          = 200.;
    REQUIRE(f.plates.set_slot_printer_bed(0, taller));
    CHECK_FALSE(f.plates.get_plate(1)->is_slice_result_valid());
}

TEST_CASE("Plate changes keep other plates' slice results", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    for (int i = 0; i < 3; ++i)
        f.plates.get_plate(i)->update_slice_result_valid_state(true);

    // Same column count: nothing is reloaded.
    REQUIRE(f.plates.create_plate() == 3);
    for (int i = 0; i < 3; ++i)
        CHECK(f.plates.get_plate(i)->is_slice_result_valid());

    f.plates.get_plate(3)->update_slice_result_valid_state(true);
    REQUIRE(f.plates.set_plate_printer_bed(3, small_bed(0)));
    CHECK_FALSE(f.plates.get_plate(3)->is_slice_result_valid());
    for (int i = 0; i < 3; ++i)
        CHECK(f.plates.get_plate(i)->is_slice_result_valid());

    // Rejected beds change no results.
    CHECK_FALSE(f.plates.set_plate_printer_bed(4, small_bed(0)));
    CHECK_FALSE(f.plates.set_plate_printer_bed(0, small_bed(2)));
    for (int i = 0; i < 3; ++i)
        CHECK(f.plates.get_plate(i)->is_slice_result_valid());

    // A column change reloads all, like upstream.
    REQUIRE(f.plates.create_plate() == 4);
    for (int i = 0; i < 4; ++i)
        CHECK_FALSE(f.plates.get_plate(i)->is_slice_result_valid());
}

TEST_CASE("A plate's new printer still moves other plates' objects", "[PartPlateRows]")
{
    PlateFixture f(3);
    ModelObject* object = f.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    const Vec2d before      = f.origin(2) + Vec2d(100., 100.);
    instance->set_offset(Vec3d(before.x(), before.y(), 10.));

    // No reload first: the call rebuilds membership.
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    const Vec2d after = instance->get_offset().head<2>();
    CHECK_THAT(after.x(), WithinAbs(f.origin(2).x() + 100., 1e-6));
    CHECK_THAT(after.y(), WithinAbs(f.origin(2).y() + 100., 1e-6));
    CHECK(f.plates.get_plate(2)->contain_instance(0, 0));
}

TEST_CASE("A slot's new bed keeps other printers' slice results", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(1)));
    REQUIRE(f.plates.set_plate_printer_bed(2, small_bed(0)));
    for (int i = 0; i < 3; ++i)
        f.plates.get_plate(i)->update_slice_result_valid_state(true);

    PlatePrinterBed bigger = small_bed(0);
    bigger.shape           = square(180.);
    REQUIRE(f.plates.set_slot_printer_bed(0, bigger));
    CHECK(f.plates.get_plate(0)->is_slice_result_valid());
    CHECK(f.plates.get_plate(1)->is_slice_result_valid());
    CHECK_FALSE(f.plates.get_plate(2)->is_slice_result_valid());
}

TEST_CASE("Removing a printer keeps other printers' slice results", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(1)));
    REQUIRE(f.plates.set_plate_printer_bed(2, small_bed(0)));
    for (int i = 0; i < 3; ++i)
        f.plates.get_plate(i)->update_slice_result_valid_state(true);

    REQUIRE(f.plates.clear_slot_printer_beds(0));
    CHECK(f.plates.get_plate(0)->is_slice_result_valid());
    CHECK(f.plates.get_plate(1)->is_slice_result_valid());
    CHECK_FALSE(f.plates.get_plate(2)->is_slice_result_valid());
}

TEST_CASE("A project bed change leaves project objects in place", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    ModelObject* object = f.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    const Vec2d before      = f.origin(2) + Vec2d(100., 100.);
    instance->set_offset(Vec3d(before.x(), before.y(), 10.));
    f.plates.reload_all_objects();

    // Like reset_size: plates move, objects stay.
    const int new_size = 300;
    REQUIRE(f.plates.set_project_printer_size(new_size, new_size, 250.));
    CHECK_THAT(f.origin(2).x(), WithinAbs(new_size * (1. + gap), 1e-6));
    check_size(f.plates.get_plate(2), new_size, new_size);
    const Vec2d after = instance->get_offset().head<2>();
    CHECK_THAT(after.x(), WithinAbs(before.x(), 1e-6));
    CHECK_THAT(after.y(), WithinAbs(before.y(), 1e-6));
}

TEST_CASE("A project bed change moves other printers' plates with their results", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    ModelObject* object = f.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    const Vec2d before      = f.origin(1) + Vec2d(50., 50.);
    instance->set_offset(Vec3d(before.x(), before.y(), 10.));
    f.plates.reload_all_objects();
    for (int i = 0; i < 3; ++i)
        f.plates.get_plate(i)->update_slice_result_valid_state(true);

    const int new_size = 300;
    REQUIRE(f.plates.set_project_printer_size(new_size, new_size, 250.));
    // The small row follows the smaller gap.
    CHECK_THAT(f.origin(1).y(), WithinAbs(-(120. + gap * new_size), 1e-6));
    check_size(f.plates.get_plate(1), 120., 120.);
    const Vec2d after = instance->get_offset().head<2>();
    CHECK_THAT(after.x(), WithinAbs(f.origin(1).x() + 50., 1e-6));
    CHECK_THAT(after.y(), WithinAbs(f.origin(1).y() + 50., 1e-6));
    CHECK(f.plates.get_plate(1)->contain_instance(0, 0));
    CHECK(f.plates.get_plate(1)->is_slice_result_valid());
    CHECK_FALSE(f.plates.get_plate(0)->is_slice_result_valid());
    CHECK_FALSE(f.plates.get_plate(2)->is_slice_result_valid());
}

TEST_CASE("A project bed change leaves off-plate objects in place", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    ModelObject* object = f.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    // Below all rows, in the unprintable area.
    const Vec2d before(100., -900.);
    instance->set_offset(Vec3d(before.x(), before.y(), 10.));
    f.plates.reload_all_objects();
    for (int i = 0; i < 3; ++i)
        REQUIRE_FALSE(f.plates.get_plate(i)->contain_instance(0, 0));

    // Like reset_size: unprintable objects stay.
    REQUIRE(f.plates.set_project_printer_size(300, 300, 250.));
    const Vec2d after = instance->get_offset().head<2>();
    CHECK_THAT(after.x(), WithinAbs(before.x(), 1e-6));
    CHECK_THAT(after.y(), WithinAbs(before.y(), 1e-6));
}

TEST_CASE("An unchanged project bed changes nothing", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    const Vec2d origin = f.origin(2);
    for (int i = 0; i < 3; ++i)
        f.plates.get_plate(i)->update_slice_result_valid_state(true);

    CHECK_FALSE(f.plates.set_project_printer_size(project_size, project_size, 300.));
    CHECK_THAT(f.origin(2).x(), WithinAbs(origin.x(), 1e-6));
    CHECK_THAT(f.origin(2).y(), WithinAbs(origin.y(), 1e-6));
    for (int i = 0; i < 3; ++i)
        CHECK(f.plates.get_plate(i)->is_slice_result_valid());
}

TEST_CASE("Each project printer dimension resets only project plates", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    for (int i = 0; i < 3; ++i)
        f.plates.get_plate(i)->update_slice_result_valid_state(true);

    // Fixture: 350 x 350 x 300.
    const auto [width, depth, height] = GENERATE(std::make_tuple(300, project_size, 300.), std::make_tuple(project_size, 300, 300.),
                                                 std::make_tuple(project_size, project_size, 250.));
    REQUIRE(f.plates.set_project_printer_size(width, depth, height));
    CHECK_FALSE(f.plates.get_plate(0)->is_slice_result_valid());
    CHECK_FALSE(f.plates.get_plate(2)->is_slice_result_valid());
    CHECK(f.plates.get_plate(1)->is_slice_result_valid());
}

TEST_CASE("Without project plates a new project printer size keeps all results", "[PartPlateRows]")
{
    PlateFixture f(2);
    REQUIRE(f.plates.set_plate_printer_bed(0, small_bed(0)));
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(1)));
    ModelObject* object = f.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    const Vec2d start       = f.origin(1) + Vec2d(50., 50.);
    instance->set_offset(Vec3d(start.x(), start.y(), 10.));
    f.plates.reload_all_objects();
    REQUIRE(f.plates.get_plate(1)->contain_instance(0, 0));
    for (int i = 0; i < 2; ++i)
        f.plates.get_plate(i)->update_slice_result_valid_state(true);

    REQUIRE(f.plates.set_project_printer_size(300, 300, 250.));
    for (int i = 0; i < 2; ++i)
        CHECK(f.plates.get_plate(i)->is_slice_result_valid());
    // Objects stay on their plates.
    CHECK(f.plates.get_plate(1)->contain_instance(0, 0));
    const Vec2d after = instance->get_offset().head<2>();
    CHECK_THAT(after.x(), WithinAbs(f.origin(1).x() + 50., 1e-6));
    CHECK_THAT(after.y(), WithinAbs(f.origin(1).y() + 50., 1e-6));
}

TEST_CASE("Plates created with a bed template join that printer's row", "[PartPlateRows]")
{
    PlateFixture f(2);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    f.plates.set_new_plate_bed(small_bed(0));
    const int index = f.plates.create_plate(false);
    REQUIRE(index == 2);
    CHECK(f.plates.get_plate(2)->printer_bed().slot == 0);
    check_size(f.plates.get_plate(2), 120., 120.);
    CHECK_THAT(f.origin(2).x(), WithinAbs(120. * (1. + gap), 1e-6));
    CHECK_THAT(f.origin(2).y(), WithinAbs(f.origin(1).y(), 1e-6));

    // Without template, new plates use project printer.
    f.plates.set_new_plate_bed(PlatePrinterBed{});
    REQUIRE(f.plates.create_plate(false) == 3);
    CHECK_FALSE(f.plates.get_plate(3)->printer_bed().assigned());
}

TEST_CASE("A slot reports stored preset changes of any kind", "[PartPlateRows]")
{
    PrinterSlot slot{"Trident", "0.20mm Standard", {"Generic PLA"}};
    // A filament name alone is no change.
    slot.changed_filament = "Generic PLA";
    CHECK_FALSE(slot.has_changes());

    const int kind = GENERATE(0, 1, 2);
    DynamicPrintConfig& changes = kind == 0 ? slot.printer_changes : kind == 1 ? slot.print_changes : slot.filament_changes;
    changes.set_key_value("layer_height", new ConfigOptionFloat(0.3));
    CHECK(slot.has_changes());
    changes.clear();
    CHECK_FALSE(slot.has_changes());
}

TEST_CASE("Printer slots survive a JSON round trip", "[PartPlateRows]")
{
    PrinterSlotsData data;
    data.active_slot     = 1;
    data.project_printer = PrinterSlot{"Ender 3 V2", "0.20mm Standard", {"Generic PLA"}};
    data.slots.push_back(PrinterSlot{"Voron 0.1", "0.20mm Voron", {"Generic PLA", "Generic PETG"}});
    data.slots.push_back(PrinterSlot{"Prusa MK4", "0.20mm MK4", {"Generic PETG"}});
    data.slots[0].print_changes.set_key_value("layer_height", new ConfigOptionFloat(0.3));
    data.slots[0].changed_filament = "Generic PLA";
    data.project_printer.printer_changes.set_key_value("printable_height", new ConfigOptionFloat(200.));

    PrinterSlotsData loaded;
    REQUIRE(printer_slots_from_json(printer_slots_to_json(data), loaded));
    CHECK(loaded.active_slot == 1);
    CHECK(loaded.project_printer.printer == "Ender 3 V2");
    CHECK_THAT(loaded.project_printer.printer_changes.opt_float("printable_height"), WithinAbs(200., 1e-9));
    REQUIRE(loaded.slots.size() == 2);
    CHECK(loaded.slots[0].printer == "Voron 0.1");
    CHECK(loaded.slots[0].print == "0.20mm Voron");
    CHECK(loaded.slots[0].filaments == std::vector<std::string>{"Generic PLA", "Generic PETG"});
    CHECK(loaded.slots[0].changed_filament == "Generic PLA");
    CHECK_THAT(loaded.slots[0].print_changes.opt_float("layer_height"), WithinAbs(0.3, 1e-9));
    CHECK_FALSE(loaded.slots[1].has_changes());
}

TEST_CASE("Invalid printer slot data is rejected and changes nothing", "[PartPlateRows]")
{
    const std::string slot = R"({"printer": "Voron 0.1", "print": "p", "filaments": ["f"], "changed_filament": ""})";
    const std::string bad  = GENERATE_COPY(
        std::string(""), std::string("not json"), std::string("[]"),
        R"({"version": 2, "active_slot": -1, "project_printer": )" + slot + R"(, "slots": []})",
        R"({"version": "1", "active_slot": -1, "project_printer": )" + slot + R"(, "slots": []})",
        R"({"version": 1, "active_slot": -1, "project_printer": )" + slot + R"(})",
        R"({"version": 1, "active_slot": 1, "project_printer": )" + slot + R"(, "slots": [)" + slot + R"(]})",
        R"({"version": 1, "active_slot": -2, "project_printer": )" + slot + R"(, "slots": []})",
        R"({"version": 1, "active_slot": -1, "project_printer": )" + slot +
            R"(, "slots": [{"printer": "", "print": "p", "filaments": [], "changed_filament": ""}]})",
        R"({"version": 1, "active_slot": -1, "project_printer": )" + slot +
            R"(, "slots": [{"printer": "x", "print": "p", "filaments": "f", "changed_filament": ""}]})",
        R"({"version": 1, "active_slot": -1, "project_printer": )" + slot +
            R"(, "slots": [{"printer": "x", "print": "p", "filaments": [], "changed_filament": "", "print_changes": {"layer_height": 0.3}}]})");

    PrinterSlotsData data;
    data.active_slot = 0;
    data.slots.push_back(PrinterSlot{"Keep", "this", {}});
    CHECK_FALSE(printer_slots_from_json(bad, data));
    CHECK(data.active_slot == 0);
    REQUIRE(data.slots.size() == 1);
    CHECK(data.slots[0].printer == "Keep");
}

TEST_CASE("Unknown keys in saved preset changes are dropped", "[PartPlateRows]")
{
    const std::string json = R"({"version": 1, "active_slot": -1,
        "project_printer": {"printer": "", "print": "", "filaments": [], "changed_filament": ""},
        "slots": [{"printer": "Voron 0.1", "print": "p", "filaments": [], "changed_filament": "",
                   "print_changes": {"layer_height": "0.3", "no_such_option": "1"}}]})";
    PrinterSlotsData data;
    REQUIRE(printer_slots_from_json(json, data));
    REQUIRE(data.slots.size() == 1);
    CHECK_THAT(data.slots[0].print_changes.opt_float("layer_height"), WithinAbs(0.3, 1e-9));
    CHECK_FALSE(data.slots[0].print_changes.has("no_such_option"));
}

TEST_CASE("Slot project values survive a JSON round trip", "[PartPlateRows]")
{
    PrinterSlotsData data;
    data.project_printer = PrinterSlot{"Ender 3 V2", "0.20mm Standard", {"Generic PLA", "Generic PETG"}};
    data.slots.push_back(PrinterSlot{"Voron 0.1", "0.20mm Voron", {"Generic PLA"}});
    data.slots.push_back(PrinterSlot{"Prusa MK4", "0.20mm MK4", {"Generic PETG"}});
    DynamicPrintConfig& project = data.project_printer.project;
    project.set_key_value("curr_bed_type", new ConfigOptionEnum<BedType>(btPTE));
    project.set_key_value("filament_colour", new ConfigOptionStrings({"#FF0000", "#00FF00"}));
    project.set_key_value("flush_volumes_matrix", new ConfigOptionFloats({0., 120., 140., 0.}));
    data.slots[0].project.set_key_value("curr_bed_type", new ConfigOptionEnum<BedType>(btEP));
    data.slots[0].project.set_key_value("extruder_nozzle_stats", new ConfigOptionStrings({"Standard#2"}));

    PrinterSlotsData loaded;
    REQUIRE(printer_slots_from_json(printer_slots_to_json(data), loaded));
    const DynamicPrintConfig& back = loaded.project_printer.project;
    CHECK(back.opt_enum<BedType>("curr_bed_type") == btPTE);
    CHECK(back.option<ConfigOptionStrings>("filament_colour")->values == std::vector<std::string>{"#FF0000", "#00FF00"});
    const std::vector<double>& flush = back.option<ConfigOptionFloats>("flush_volumes_matrix")->values;
    REQUIRE(flush.size() == 4);
    CHECK_THAT(flush[1], WithinAbs(120., 1e-9));
    CHECK_THAT(flush[2], WithinAbs(140., 1e-9));
    REQUIRE(loaded.slots.size() == 2);
    CHECK(loaded.slots[0].project.opt_enum<BedType>("curr_bed_type") == btEP);
    CHECK(loaded.slots[0].project.option<ConfigOptionStrings>("extruder_nozzle_stats")->values == std::vector<std::string>{"Standard#2"});
    CHECK(loaded.slots[1].project.empty());
}

TEST_CASE("Printer slot files without project values still load", "[PartPlateRows]")
{
    // Written before slots kept project values.
    const std::string json = R"({"version": 1, "active_slot": 0,
        "project_printer": {"printer": "Ender 3 V2", "print": "p", "filaments": ["Generic PLA"], "changed_filament": ""},
        "slots": [{"printer": "Voron 0.1", "print": "p", "filaments": ["Generic PETG"], "changed_filament": "",
                   "print_changes": {"layer_height": "0.3"}}]})";
    PrinterSlotsData data;
    REQUIRE(printer_slots_from_json(json, data));
    CHECK(data.active_slot == 0);
    CHECK(data.project_printer.project.empty());
    REQUIRE(data.slots.size() == 1);
    CHECK(data.slots[0].filaments == std::vector<std::string>{"Generic PETG"});
    CHECK_THAT(data.slots[0].print_changes.opt_float("layer_height"), WithinAbs(0.3, 1e-9));
    CHECK(data.slots[0].project.empty());
}

TEST_CASE("Invalid slot project values are rejected and change nothing", "[PartPlateRows]")
{
    const std::string project     = GENERATE(std::string(R"("x")"), std::string("[]"), std::string("null"),
                                             std::string(R"({"curr_bed_type": 3})"), std::string(R"({"filament_colour": "\"#FF0000"})"),
                                             std::string(R"({"filament_map": "nil"})"));
    const bool on_project_printer = GENERATE(true, false);
    const std::string fields      = R"("printer": "Voron 0.1", "print": "p", "filaments": ["f"], "changed_filament": "")";
    const std::string good_slot   = "{" + fields + "}";
    const std::string bad_slot    = "{" + fields + R"(, "project": )" + project + "}";
    const std::string json = R"({"version": 1, "active_slot": -1, "project_printer": )" + (on_project_printer ? bad_slot : good_slot) +
                             R"(, "slots": [)" + (on_project_printer ? good_slot : bad_slot) + "]}";

    PrinterSlotsData data;
    data.active_slot = 0;
    data.slots.push_back(PrinterSlot{"Keep", "this", {}});
    data.slots[0].project.set_key_value("curr_bed_type", new ConfigOptionEnum<BedType>(btEP));
    CHECK_FALSE(printer_slots_from_json(json, data));
    CHECK(data.active_slot == 0);
    REQUIRE(data.slots.size() == 1);
    CHECK(data.slots[0].printer == "Keep");
    CHECK(data.slots[0].project.opt_enum<BedType>("curr_bed_type") == btEP);
}

TEST_CASE("Unknown slot project values fall back like project files", "[PartPlateRows]")
{
    const std::string json = R"({"version": 1, "active_slot": -1,
        "project_printer": {"printer": "", "print": "", "filaments": [], "changed_filament": "",
                            "project": {"curr_bed_type": "Glass Plate", "no_such_option": "1",
                                        "filament_colour": "\"#FF0000\""}},
        "slots": []})";
    PrinterSlotsData data;
    REQUIRE(printer_slots_from_json(json, data));
    const DynamicPrintConfig& project = data.project_printer.project;
    // Unknown enum values take the option default.
    const BedType fallback = print_config_def.get("curr_bed_type")->get_default_value<ConfigOptionEnum<BedType>>()->value;
    CHECK(project.opt_enum<BedType>("curr_bed_type") == fallback);
    CHECK_FALSE(project.has("no_such_option"));
    CHECK(project.option<ConfigOptionStrings>("filament_colour")->values == std::vector<std::string>{"#FF0000"});
}

TEST_CASE("A stored bed survives a JSON round trip", "[PartPlateRows]")
{
    PrinterSlotsData data;
    data.project_printer = PrinterSlot{"Ender 3 V2", "0.20mm Standard", {"Generic PLA"}};
    data.slots.push_back(PrinterSlot{"Voron 0.1", "0.20mm Voron", {"Generic PLA"}});
    PlatePrinterBed bed  = small_bed(0);
    bed.exclude_areas    = square(20.);
    bed.extruder_areas   = {square(120.), square(100.)};
    bed.extruder_heights = {115., 100.};
    const bool   on_project_printer = GENERATE(false, true);
    PrinterSlot& slot               = on_project_printer ? data.project_printer : data.slots[0];
    slot.project.set_key_value("curr_bed_type", new ConfigOptionEnum<BedType>(btEP));
    store_slot_bed(slot, bed);
    // Project printer: clearances as store_printer_slots copies them.
    DynamicPrintConfig printer;
    printer.set_key_value("extruder_clearance_height_to_lid", new ConfigOptionFloat(90.5));
    printer.set_key_value("extruder_clearance_height_to_rod", new ConfigOptionFloat(36.));
    if (on_project_printer)
        slot.project.apply_only(printer, {"extruder_clearance_height_to_lid", "extruder_clearance_height_to_rod"}, true);

    PrinterSlotsData loaded;
    REQUIRE(printer_slots_from_json(printer_slots_to_json(data), loaded));
    REQUIRE(loaded.slots.size() == 1);
    // Keys and types as printer_bed_from reads.
    const DynamicPrintConfig& back = on_project_printer ? loaded.project_printer.project : loaded.slots[0].project;
    const auto* area             = back.option<ConfigOptionPoints>("printable_area");
    const auto* height           = back.option<ConfigOptionFloat>("printable_height");
    const auto* exclude          = back.option<ConfigOptionPoints>("bed_exclude_area");
    const auto* extruder_areas   = back.option<ConfigOptionPointsGroups>("extruder_printable_area");
    const auto* extruder_heights = back.option<ConfigOptionFloatsNullable>("extruder_printable_height");
    REQUIRE(area);
    REQUIRE(height);
    REQUIRE(exclude);
    REQUIRE(extruder_areas);
    REQUIRE(extruder_heights);
    check_points(area->values, square(120.));
    CHECK_THAT(height->value, WithinAbs(115., 1e-9));
    check_points(exclude->values, square(20.));
    REQUIRE(extruder_areas->values.size() == 2);
    check_points(extruder_areas->values[1], square(100.));
    CHECK(extruder_heights->values == std::vector<double>{115., 100.});
    const auto* lid = back.option<ConfigOptionFloat>("extruder_clearance_height_to_lid");
    const auto* rod = back.option<ConfigOptionFloat>("extruder_clearance_height_to_rod");
    if (on_project_printer) {
        REQUIRE(lid);
        REQUIRE(rod);
        CHECK_THAT(lid->value, WithinAbs(90.5, 1e-9));
        CHECK_THAT(rod->value, WithinAbs(36., 1e-9));
    } else {
        CHECK_FALSE(lid);
        CHECK_FALSE(rod);
    }
    // Other project values stay.
    CHECK(back.opt_enum<BedType>("curr_bed_type") == btEP);
    // The other printer gets no bed.
    const DynamicPrintConfig& other = on_project_printer ? loaded.slots[0].project : loaded.project_printer.project;
    CHECK_FALSE(other.has("printable_area"));
}

TEST_CASE("A stored bed needs only area and height", "[PartPlateRows]")
{
    const std::string project = R"("project": {"printable_area": "0x0,120x0,120x120,0x120", "printable_height": "115"})";
    const std::string fields  = R"("print": "p", "filaments": ["f"], "changed_filament": "", )" + project;
    const std::string json    = R"({"version": 1, "active_slot": 0, "project_printer": {"printer": "Ender 3 V2", )" + fields +
                             R"(}, "slots": [{"printer": "Voron 0.1", )" + fields + "}]}";
    PrinterSlotsData data;
    REQUIRE(printer_slots_from_json(json, data));
    REQUIRE(data.slots.size() == 1);
    for (const DynamicPrintConfig* read : {&data.project_printer.project, &data.slots[0].project}) {
        const auto* area   = read->option<ConfigOptionPoints>("printable_area");
        const auto* height = read->option<ConfigOptionFloat>("printable_height");
        REQUIRE(area);
        REQUIRE(height);
        PlatePrinterBed usable;
        usable.shape  = area->values;
        usable.height = height->value;
        CHECK(GUI::PartPlateList::valid_printer_bed(usable));
        check_points(usable.shape, square(120.));
        CHECK_FALSE(read->has("bed_exclude_area"));
        CHECK_FALSE(read->has("extruder_printable_area"));
        // Clearances missing: loading keeps the current ones.
        CHECK_FALSE(read->has("extruder_clearance_height_to_lid"));
        CHECK_FALSE(read->has("extruder_clearance_height_to_rod"));
    }
}

TEST_CASE("Unusable stored beds still load the printer", "[PartPlateRows]")
{
    const std::string bed = GENERATE(std::string(R"("printable_area": "0x0,120x0", "printable_height": "120")"),
                                     std::string(R"("printable_area": "0x0,0x60,0x120", "printable_height": "120")"),
                                     std::string(R"("printable_area": "", "printable_height": "120")"),
                                     std::string(R"("printable_area": "0x0,120x0,120x120,0x120", "printable_height": "0")"),
                                     std::string(R"("printable_area": "0x0,120x0,120x120,0x120", "printable_height": "-1")"),
                                     std::string(R"("printable_area": "0x0,120x0,120x120,0x120")"),
                                     std::string(R"("printable_height": "120")"));
    const bool        on_project_printer = GENERATE(false, true);
    const std::string fields             = R"("print": "p", "filaments": ["f"], "changed_filament": "")";
    const std::string project            = R"(, "project": {"curr_bed_type": "Engineering Plate", )" + bed + "}";
    const std::string json = R"({"version": 1, "active_slot": 0, "project_printer": {"printer": "Ender 3 V2", )" + fields +
                             (on_project_printer ? project : std::string()) + R"(}, "slots": [{"printer": "Voron 0.1", )" + fields +
                             (on_project_printer ? std::string() : project) + "}]}";
    PrinterSlotsData data;
    REQUIRE(printer_slots_from_json(json, data));
    CHECK(data.project_printer.printer == "Ender 3 V2");
    REQUIRE(data.slots.size() == 1);
    CHECK(data.slots[0].printer == "Voron 0.1");
    const DynamicPrintConfig& read = on_project_printer ? data.project_printer.project : data.slots[0].project;
    CHECK(read.opt_enum<BedType>("curr_bed_type") == btEP);
    // Loading falls back: key missing or bed invalid.
    const auto* area   = read.option<ConfigOptionPoints>("printable_area");
    const auto* height = read.option<ConfigOptionFloat>("printable_height");
    if (area != nullptr && height != nullptr) {
        PlatePrinterBed unusable;
        unusable.shape  = area->values;
        unusable.height = height->value;
        CHECK_FALSE(GUI::PartPlateList::valid_printer_bed(unusable));
    }
}

namespace {

// Keys and types as printer_bed_from in Plater.cpp.
std::optional<PlatePrinterBed> bed_from(const DynamicPrintConfig& config)
{
    const auto* area   = config.option<ConfigOptionPoints>("printable_area");
    const auto* height = config.option<ConfigOptionFloat>("printable_height");
    if (area == nullptr || height == nullptr)
        return std::nullopt;
    PlatePrinterBed bed;
    bed.shape  = make_counter_clockwise(area->values);
    bed.height = height->value;
    if (const auto* opt = config.option<ConfigOptionPoints>("bed_exclude_area"))
        bed.exclude_areas = opt->values;
    if (const auto* opt = config.option<ConfigOptionPointsGroups>("extruder_printable_area"))
        bed.extruder_areas = opt->values;
    if (const auto* opt = config.option<ConfigOptionFloatsNullable>("extruder_printable_height"))
        bed.extruder_heights = opt->values;
    return bed;
}

} // namespace

TEST_CASE("The saved plate bed as placeholder keeps layout and objects", "[PartPlateRows]")
{
    // Decimals, negative origin; second needs over 6 digits.
    const bool      exact = GENERATE(true, false);
    const double    x     = exact ? 250.5 : 250.1234567;
    const double    y     = exact ? 210.4 : 210.7654321;
    PlatePrinterBed bed;
    bed.slot          = 0;
    bed.shape         = {Vec2d(0., -4.), Vec2d(x, -4.), Vec2d(x, y), Vec2d(0., y)};
    bed.exclude_areas = {Vec2d(0., -4.), Vec2d(20.5, -4.), Vec2d(20.5, 16.4), Vec2d(0., 16.4)};
    bed.height        = exact ? 220.25 : 220.1234567;

    // Saved with the printer present.
    PlateFixture saved(3);
    REQUIRE(saved.plates.set_plate_printer_bed(1, bed));
    PrinterSlotsData data;
    data.project_printer = PrinterSlot{"Ender 3 V2", "0.20mm Standard", {"Generic PLA"}};
    data.slots.push_back(PrinterSlot{"Voron 0.2", "0.20mm Voron", {"Generic PLA"}});
    store_slot_bed(data.slots[0], saved.plates.get_plate(1)->printer_bed());
    PrinterSlotsData read;
    REQUIRE(printer_slots_from_json(printer_slots_to_json(data), read));
    REQUIRE(read.slots.size() == 1);
    std::optional<PlatePrinterBed> stored = bed_from(read.slots[0].project);
    REQUIRE(stored);
    REQUIRE(GUI::PartPlateList::valid_printer_bed(*stored));
    stored->slot = 0;
    REQUIRE(stored->shape.size() == bed.shape.size());
    for (size_t i = 0; i < bed.shape.size(); ++i) {
        CHECK_THAT(stored->shape[i].x(), WithinAbs(bed.shape[i].x(), 1e-3));
        CHECK_THAT(stored->shape[i].y(), WithinAbs(bed.shape[i].y(), 1e-3));
    }
    // 6 significant digits, as ConfigOptionPoints writes.
    CHECK((stored->shape == bed.shape) == exact);
    CHECK((stored->height == bed.height) == exact);
    check_points(stored->exclude_areas, bed.exclude_areas);
    CHECK(stored->extruder_areas.empty());
    // An empty list reads back as one zero.
    CHECK(stored->extruder_heights == std::vector<double>{0.});

    // Loaded without it: the stored bed as placeholder.
    PlateFixture   loaded(3);
    ModelObject*   object   = loaded.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    const Vec2d    centre   = saved.origin(1) + Vec2d(100., 100.);
    instance->set_offset(Vec3d(centre.x(), centre.y(), 10.));
    loaded.plates.load_printer_beds({PlatePrinterBed{}, *stored});
    for (int i = 0; i < 3; ++i) {
        CHECK_THAT(loaded.origin(i).x(), WithinAbs(saved.origin(i).x(), 1e-6));
        CHECK_THAT(loaded.origin(i).y(), WithinAbs(saved.origin(i).y(), 1e-6));
    }
    loaded.plates.reload_all_objects();
    CHECK(loaded.plates.get_plate(1)->contain_instance(0, 0));
    loaded.plates.get_plate(1)->update_slice_result_valid_state(true);

    // The printer returns with its full bed.
    PlatePrinterBed real = bed;
    real.height_to_lid   = 30.f;
    REQUIRE(loaded.plates.set_slot_printer_bed(0, real));
    CHECK_THAT(instance->get_offset().x(), WithinAbs(centre.x(), 1e-9));
    CHECK_THAT(instance->get_offset().y(), WithinAbs(centre.y(), 1e-9));
    CHECK(loaded.plates.get_plate(1)->contain_instance(0, 0));
    // Only a rounded bed invalidates the result.
    CHECK(loaded.plates.get_plate(1)->is_slice_result_valid() == exact);
}

TEST_CASE("Loading gives project plates the project printer's heights", "[PartPlateRows]")
{
    // Opened with another printer: height 300, limits 0.
    PlateFixture f(3);
    int          width, depth;
    double       height;
    f.plates.get_plate_size(width, depth, height);
    REQUIRE(height == 300.);
    // Same height: no resize, limits still apply.
    const double project_height = GENERATE(250., 300.);
    f.plates.set_height_limits(90.5f, 36.f);
    CHECK(f.plates.set_project_printer_size(width, depth, project_height) == (project_height != 300.));
    f.plates.load_printer_beds({PlatePrinterBed{}, small_bed(0)});
    // The active bed set again moves nothing.
    ModelObject* object = f.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    const Vec2d    centre   = f.origin(1) + Vec2d(60., 60.);
    instance->set_offset(Vec3d(centre.x(), centre.y(), 10.));
    PlatePrinterBed broken = small_bed(0);
    broken.height          = 0.;
    CHECK_FALSE(f.plates.set_slot_printer_bed(0, broken));
    PlatePrinterBed active = small_bed(0);
    active.height_to_lid   = 20.f;
    REQUIRE(f.plates.set_slot_printer_bed(0, active));
    CHECK_THAT(instance->get_offset().x(), WithinAbs(centre.x(), 1e-9));
    CHECK_THAT(instance->get_offset().y(), WithinAbs(centre.y(), 1e-9));
    CHECK(f.plates.get_plate(1)->printer_bed() == active);

    f.plates.get_plate_size(width, depth, height);
    CHECK(width == project_size);
    CHECK(depth == project_size);
    CHECK(height == project_height);
    float lid, rod;
    f.plates.get_height_limits(lid, rod);
    CHECK(lid == 90.5f);
    CHECK(rod == 36.f);
    CHECK_THAT(f.plates.get_plate(0)->get_plate_box().max.z(), WithinAbs(project_height, 1e-3));
    CHECK_THAT(f.plates.get_plate(2)->get_plate_box().max.z(), WithinAbs(project_height, 1e-3));
    // The other printer's plate keeps its own.
    CHECK_THAT(f.plates.get_plate(1)->get_plate_box().max.z(), WithinAbs(115., 1e-3));
}

TEST_CASE("Loaded slots without plates keep their changes", "[PartPlateRows]")
{
    PlateFixture f(2);
    PrinterSlot  kept{"Prusa MK4", "0.20mm MK4", {"Generic PETG"}};
    kept.print_changes.set_key_value("layer_height", new ConfigOptionFloat(0.3));
    f.plates.set_printer_slots({PrinterSlot{"Voron 0.2", "0.20mm Voron", {"Generic PLA"}}, kept},
                               PrinterSlot{"Ender 3 V2", "0.20mm Standard", {"Generic PLA"}});
    f.plates.load_printer_beds({PlatePrinterBed{}, small_bed(0)});

    REQUIRE(f.plates.printer_slot(1) != nullptr);
    CHECK(f.plates.first_plate_of_slot(1) == -1);
    CHECK_THAT(f.plates.printer_slot(1)->print_changes.opt_float("layer_height"), WithinAbs(0.3, 1e-9));
    // Adding the printer again finds its slot.
    CHECK(f.plates.find_or_add_printer_slot("Prusa MK4") == 1);
    CHECK(f.plates.find_or_add_printer_slot("Trident") == 2);
}

TEST_CASE("Saved printer slots list plate slots first, then kept changes", "[PartPlateRows]")
{
    std::vector<PrinterSlot> slots{PrinterSlot{"Voron 0.2", "0.20mm Voron", {"Generic PLA"}},
                                   PrinterSlot{"Prusa MK4", "0.20mm MK4", {"Generic PETG"}},
                                   PrinterSlot{"Trident", "0.20mm Trident", {"Generic PLA"}}};
    slots[1].print_changes.set_key_value("layer_height", new ConfigOptionFloat(0.3));
    std::vector<int> saved_index;
    // Plate 0: project printer; plate 3: unknown slot.
    const std::optional<PrinterSlotsData> data = select_saved_printer_slots(slots, {-1, 2, 0, 7}, 0, saved_index);
    REQUIRE(data.has_value());
    REQUIRE(data->slots.size() == 3);
    CHECK(data->slots[0].printer == "Trident");
    CHECK(data->slots[1].printer == "Voron 0.2");
    CHECK(data->slots[2].printer == "Prusa MK4");
    CHECK(saved_index == std::vector<int>{-1, 0, 1, -1});
    CHECK(data->active_slot == 1);

    PrinterSlotsData loaded;
    REQUIRE(printer_slots_from_json(printer_slots_to_json(*data), loaded));
    REQUIRE(loaded.slots.size() == 3);
    CHECK_THAT(loaded.slots[2].print_changes.opt_float("layer_height"), WithinAbs(0.3, 1e-9));
}

TEST_CASE("Saved printer slots skip unchanged and active plate-less slots", "[PartPlateRows]")
{
    std::vector<PrinterSlot> slots{PrinterSlot{"Voron 0.2", "0.20mm Voron", {"Generic PLA"}},
                                   PrinterSlot{"Prusa MK4", "0.20mm MK4", {"Generic PETG"}}};
    std::vector<int>         saved_index;
    // No own plates, project printer active, no changes.
    CHECK_FALSE(select_saved_printer_slots(slots, {-1, -1}, -1, saved_index).has_value());
    CHECK(saved_index == std::vector<int>{-1, -1});

    slots[0].printer_changes.set_key_value("printable_height", new ConfigOptionFloat(200.));
    slots[1].print_changes.set_key_value("layer_height", new ConfigOptionFloat(0.3));
    // The active slot's changes are in the presets.
    const std::optional<PrinterSlotsData> data = select_saved_printer_slots(slots, {-1, -1}, 0, saved_index);
    REQUIRE(data.has_value());
    REQUIRE(data->slots.size() == 1);
    CHECK(data->slots[0].printer == "Prusa MK4");
    CHECK(data->active_slot == -1);
    CHECK(saved_index == std::vector<int>{-1, -1});
}

TEST_CASE("Loaded printer beds form rows without moving objects", "[PartPlateRows]")
{
    PlateFixture   f(3);
    ModelObject*   object   = f.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    instance->set_offset(Vec3d(500., 500., 10.));

    f.plates.load_printer_beds({PlatePrinterBed{}, small_bed(0)});
    CHECK(f.plates.has_printer_beds());
    CHECK(f.plates.get_plate(1)->printer_bed().slot == 0);
    CHECK_FALSE(f.plates.get_plate(2)->printer_bed().assigned());
    CHECK_THAT(f.origin(1).y(), WithinAbs(-(120. + gap * project_size), 1e-6));
    check_size(f.plates.get_plate(1), 120., 120.);
    // The file already holds the row positions.
    CHECK_THAT(instance->get_offset().x(), WithinAbs(500., 1e-9));
    CHECK_THAT(instance->get_offset().y(), WithinAbs(500., 1e-9));
}

TEST_CASE("Loaded beds with unknown slots or invalid shapes are dropped", "[PartPlateRows]")
{
    PlateFixture    f(2);
    PlatePrinterBed bed     = small_bed(0);
    const int       variant = GENERATE(0, 1, 2);
    switch (variant) {
    case 0: bed.slot = 2; break;
    case 1: bed.shape.resize(2); break;
    case 2: bed.height = -1.; break;
    }
    f.plates.load_printer_beds({PlatePrinterBed{}, bed});
    CHECK_FALSE(f.plates.has_printer_beds());
    check_size(f.plates.get_plate(1), project_size, project_size);
}

TEST_CASE("Setting printer slots replaces slots and project printer", "[PartPlateRows]")
{
    PlateFixture f(1);
    f.plates.set_printer_slots({PrinterSlot{"Prusa MK4", "p", {}}}, PrinterSlot{"Ender 3 V2", "q", {}});
    REQUIRE(f.plates.printer_slots().size() == 1);
    CHECK(f.plates.printer_slot(0)->printer == "Prusa MK4");
    CHECK(f.plates.printer_slot(-1)->printer == "Ender 3 V2");
    CHECK(f.plates.printer_slot(1) == nullptr);
}

TEST_CASE("Plates of a slot are found and counted", "[PartPlateRows]")
{
    PlateFixture f(4);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    REQUIRE(f.plates.set_plate_printer_bed(3, small_bed(0)));
    CHECK(f.plates.first_plate_of_slot(0) == 1);
    CHECK(f.plates.plate_count_of_slot(0) == 2);
    // Slot -1 is the project printer.
    CHECK(f.plates.first_plate_of_slot(-1) == 0);
    CHECK(f.plates.plate_count_of_slot(-1) == 2);
    CHECK(f.plates.first_plate_of_slot(1) == -1);
    CHECK(f.plates.plate_count_of_slot(1) == 0);
    CHECK(f.plates.first_plate_of_slot(7) == -1);
}

TEST_CASE("Only plates with objects or G-code need their printer", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(2, small_bed(0)));
    for (int i = 0; i < 3; ++i)
        CHECK_FALSE(f.plates.plate_needs_printer(i));

    ModelObject* object = f.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    const Vec2d    on_plate = f.origin(2) + Vec2d(30., 30.);
    instance->set_offset(Vec3d(on_plate.x(), on_plate.y(), 10.));
    f.plates.reload_all_objects();
    REQUIRE(f.plates.get_plate(2)->contain_instance(0, 0));
    CHECK(f.plates.plate_needs_printer(2));
    CHECK_FALSE(f.plates.plate_needs_printer(0));
    CHECK_FALSE(f.plates.plate_needs_printer(1));

    // Unprintable objects still belong to the plate.
    instance->printable = false;
    f.plates.reload_all_objects();
    CHECK_FALSE(f.plates.get_plate(2)->has_printable_instances());
    CHECK(f.plates.plate_needs_printer(2));

    // Partly outside the bed still needs it.
    instance->printable = true;
    const Vec2d on_edge = f.origin(2) + Vec2d(115., 30.);
    instance->set_offset(Vec3d(on_edge.x(), on_edge.y(), 10.));
    f.plates.reload_all_objects();
    REQUIRE(f.plates.get_plate(2)->contain_instance(0, 0));
    CHECK_FALSE(f.plates.get_plate(2)->has_printable_instances());
    CHECK(f.plates.plate_needs_printer(2));

    // A loaded G-code result needs the printer too.
    f.plates.get_plate(1)->update_slice_result_valid_state(true);
    CHECK(f.plates.plate_needs_printer(1));
    f.plates.get_plate(1)->update_slice_result_valid_state(false);
    CHECK_FALSE(f.plates.plate_needs_printer(1));
}

TEST_CASE("Invalid plate indices need no printer", "[PartPlateRows]")
{
    PlateFixture f(2);
    f.plates.get_plate(0)->update_slice_result_valid_state(true);
    f.plates.get_plate(1)->update_slice_result_valid_state(true);
    const int index = GENERATE(-1, 2, 99);
    CHECK_FALSE(f.plates.plate_needs_printer(index));
}

TEST_CASE("Removing a printer moves its plates and objects back", "[PartPlateRows]")
{
    PlateFixture f(3);
    const Vec2d  legacy = f.origin(2);
    REQUIRE(f.plates.set_plate_printer_bed(2, small_bed(0)));
    ModelObject* object = f.model.add_object();
    object->add_volume(make_cube(20., 20., 20.));
    ModelInstance* instance = object->add_instance();
    const Vec2d    in_row   = f.origin(2) + Vec2d(30., 30.);
    instance->set_offset(Vec3d(in_row.x(), in_row.y(), 10.));
    f.plates.reload_all_objects();

    REQUIRE(f.plates.clear_slot_printer_beds(0));
    CHECK_FALSE(f.plates.has_printer_beds());
    CHECK_THAT(f.origin(2).x(), WithinAbs(legacy.x(), 1e-6));
    CHECK_THAT(f.origin(2).y(), WithinAbs(legacy.y(), 1e-6));
    // Orca keeps objects centred when sizes change.
    const double centred = 30. + (project_size - 120.) / 2.;
    CHECK_THAT(instance->get_offset().x(), WithinAbs(legacy.x() + centred, 1e-6));
    CHECK_THAT(instance->get_offset().y(), WithinAbs(legacy.y() + centred, 1e-6));
    CHECK(f.plates.get_plate(2)->contain_instance(0, 0));
}

TEST_CASE("Removing a printer keeps other printers' plates", "[PartPlateRows]")
{
    PlateFixture f(3);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    REQUIRE(f.plates.set_plate_printer_bed(2, small_bed(1)));
    REQUIRE(f.plates.clear_slot_printer_beds(0));
    CHECK(f.plates.get_plate(1)->printer_bed().slot == -1);
    CHECK(f.plates.get_plate(2)->printer_bed().slot == 1);
    CHECK(f.plates.has_printer_beds());
    check_size(f.plates.get_plate(1), project_size, project_size);
    check_size(f.plates.get_plate(2), 120., 120.);
}

TEST_CASE("Removing a printer without plates or an invalid slot does nothing", "[PartPlateRows]")
{
    PlateFixture f(2);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    const int slot = GENERATE(-1, 1, 5);
    CHECK_FALSE(f.plates.clear_slot_printer_beds(slot));
    CHECK(f.plates.get_plate(1)->printer_bed().slot == 0);
}

TEST_CASE("A deleted printer's plates take the target slot's bed", "[PartPlateRows]")
{
    PlateFixture    f(4);
    PlatePrinterBed target = small_bed(1);
    target.shape           = square(150.);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    REQUIRE(f.plates.set_plate_printer_bed(2, target));
    REQUIRE(f.plates.set_plate_printer_bed(3, small_bed(0)));
    for (int i = 0; i < 4; ++i)
        f.plates.get_plate(i)->update_slice_result_valid_state(true);

    REQUIRE(f.plates.clear_slot_printer_beds(0, 1));
    CHECK(f.plates.first_plate_of_slot(0) == -1);
    CHECK(f.plates.plate_count_of_slot(1) == 3);
    CHECK(f.plates.get_plate(0)->printer_bed().slot == -1);
    CHECK(f.plates.get_plate(1)->printer_bed() == target);
    CHECK(f.plates.get_plate(3)->printer_bed() == target);
    check_size(f.plates.get_plate(1), 150., 150.);
    check_size(f.plates.get_plate(3), 150., 150.);
    // Only the moved plates lose their results.
    CHECK(f.plates.get_plate(0)->is_slice_result_valid());
    CHECK_FALSE(f.plates.get_plate(1)->is_slice_result_valid());
    CHECK(f.plates.get_plate(2)->is_slice_result_valid());
    CHECK_FALSE(f.plates.get_plate(3)->is_slice_result_valid());
}

TEST_CASE("Plates join no plate-less, unknown or own slot", "[PartPlateRows]")
{
    PlateFixture f(2);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    // Slot 1 exists, but has no plates.
    const int to = GENERATE(0, 1, 5, -2);
    CHECK_FALSE(f.plates.clear_slot_printer_beds(0, to));
    CHECK(f.plates.get_plate(0)->printer_bed().slot == -1);
    CHECK(f.plates.get_plate(1)->printer_bed().slot == 0);
}

TEST_CASE("The project printer's plates do not move", "[PartPlateRows]")
{
    PlateFixture f(2);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    CHECK_FALSE(f.plates.clear_slot_printer_beds(-1, 0));
    CHECK(f.plates.get_plate(0)->printer_bed().slot == -1);
    CHECK(f.plates.get_plate(1)->printer_bed().slot == 0);
}

TEST_CASE("Supported bed types drop the model's unsupported labels", "[PartPlateRows]")
{
    // BLOCKS RF50 names four labels.
    CHECK(supported_bed_types({"Smooth Cool Plate", "Engineering Plate", "Textured Cool Plate", "Cool Plate (SuperTack)"}) ==
          std::vector<BedType>{btPEI, btPTE});
    // A1 mini: "Cool Plate" matches no label.
    CHECK(supported_bed_types({"Cool Plate", "Engineering Plate"}) == std::vector<BedType>{btPC, btPEI, btPTE, btPCT, btSuperTack});
    CHECK(supported_bed_types({"Smooth Cool Plate", "Engineering Plate", "Smooth High Temp Plate", "Textured PEI Plate",
                               "Textured Cool Plate", "Cool Plate (SuperTack)"})
              .empty());
}

TEST_CASE("Unknown or empty bed type names keep all bed types", "[PartPlateRows]")
{
    const std::vector<BedType> all{btPC, btEP, btPEI, btPTE, btPCT, btSuperTack};
    CHECK(supported_bed_types({}) == all);
    // Values and wrong case are not labels.
    const std::string name = GENERATE(as<std::string>{}, "", "Cool Plate", "High Temp Plate", "Supertack Plate", "engineering plate",
                                      " Engineering Plate");
    CHECK(supported_bed_types({name}) == all);
}

TEST_CASE("A printer's plates are found outside the excluded slot", "[PartPlateRows]")
{
    PlateFixture f(4);
    f.plates.printer_slot(-1)->printer = "Ender 3 V2";
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(1)));
    REQUIRE(f.plates.set_plate_printer_bed(3, small_bed(0)));
    CHECK(f.plates.first_plate_of_printer("Trident", -1) == 1);
    CHECK(f.plates.first_plate_of_printer("Voron 0.2", -1) == 3);
    // The project printer is slot -1.
    CHECK(f.plates.first_plate_of_printer("Ender 3 V2", 0) == 0);
    // An unknown excluded slot excludes nothing.
    CHECK(f.plates.first_plate_of_printer("Trident", 7) == 1);
}

TEST_CASE("The excluded slot's own plates are skipped", "[PartPlateRows]")
{
    PlateFixture f(3);
    f.plates.printer_slot(-1)->printer = "Ender 3 V2";
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(1)));
    CHECK(f.plates.first_plate_of_printer("Ender 3 V2", -1) == -1);
    CHECK(f.plates.first_plate_of_printer("Trident", 1) == -1);
}

TEST_CASE("Twins are found in plate order", "[PartPlateRows]")
{
    PlateFixture f(3);
    f.plates.set_printer_slots({PrinterSlot{"Trident", "p", {}}, PrinterSlot{"Trident", "q", {}}}, PrinterSlot{"Ender 3 V2", "r", {}});
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(1)));
    REQUIRE(f.plates.set_plate_printer_bed(2, small_bed(0)));
    CHECK(f.plates.first_plate_of_printer("Trident", -1) == 1);
    CHECK(f.plates.first_plate_of_printer("Trident", 1) == 2);
    CHECK(f.plates.first_plate_of_printer("Trident", 0) == 1);
}

TEST_CASE("Unknown, empty or plate-less printers have no plate", "[PartPlateRows]")
{
    PlateFixture f(2);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    // Slot 1 exists, but has no plates.
    const std::string printer = GENERATE(std::string("Trident"), std::string("Voron 2.4"), std::string());
    // The unnamed project printer must not match "".
    const int except_slot = GENERATE(-1, 0);
    CHECK(f.plates.first_plate_of_printer(printer, except_slot) == -1);
}

namespace {

// Availability by name; records each query.
struct PresetLookup
{
    std::set<std::string>                          missing;
    std::vector<std::pair<Preset::Type, std::string>> asked;

    std::function<bool(Preset::Type, const std::string&)> fn()
    {
        return [this](Preset::Type type, const std::string& name) {
            asked.emplace_back(type, name);
            return missing.count(name) == 0;
        };
    }
};

} // namespace

TEST_CASE("A slot with all presets misses nothing", "[PartPlateRows]")
{
    PresetLookup lookup;
    const PrinterSlot slot{"Voron 0.1", "0.20mm Voron", {"Generic PLA", "Generic PETG"}};
    CHECK_FALSE(missing_slot_preset(slot, lookup.fn()).has_value());
    const std::vector<std::pair<Preset::Type, std::string>> expected{{Preset::TYPE_PRINTER, "Voron 0.1"},
                                                                     {Preset::TYPE_PRINT, "0.20mm Voron"},
                                                                     {Preset::TYPE_FILAMENT, "Generic PLA"},
                                                                     {Preset::TYPE_FILAMENT, "Generic PETG"}};
    CHECK(lookup.asked == expected);
}

TEST_CASE("A slot without printer checks no presets", "[PartPlateRows]")
{
    PresetLookup lookup;
    lookup.missing = {"", "0.20mm Voron", "Generic PLA"};
    const PrinterSlot slot{"", "0.20mm Voron", {"Generic PLA"}};
    CHECK_FALSE(missing_slot_preset(slot, lookup.fn()).has_value());
    CHECK(lookup.asked.empty());
}

TEST_CASE("A missing printer is reported before other presets", "[PartPlateRows]")
{
    PresetLookup lookup;
    lookup.missing = {"Voron 0.1", "0.20mm Voron", "Generic PLA"};
    const std::optional<MissingSlotPreset> missing =
        missing_slot_preset(PrinterSlot{"Voron 0.1", "0.20mm Voron", {"Generic PLA"}}, lookup.fn());
    REQUIRE(missing.has_value());
    CHECK(missing->type == Preset::TYPE_PRINTER);
    CHECK(missing->name == "Voron 0.1");
    CHECK(lookup.asked.size() == 1);
}

TEST_CASE("A missing print is reported before filaments", "[PartPlateRows]")
{
    PresetLookup lookup;
    lookup.missing = {"0.20mm Voron", "Generic PLA"};
    const std::optional<MissingSlotPreset> missing =
        missing_slot_preset(PrinterSlot{"Voron 0.1", "0.20mm Voron", {"Generic PLA"}}, lookup.fn());
    REQUIRE(missing.has_value());
    CHECK(missing->type == Preset::TYPE_PRINT);
    CHECK(missing->name == "0.20mm Voron");
}

TEST_CASE("The first missing filament is reported", "[PartPlateRows]")
{
    PresetLookup lookup;
    lookup.missing = {"Generic PETG", "Generic ABS"};
    const std::optional<MissingSlotPreset> missing =
        missing_slot_preset(PrinterSlot{"Voron 0.1", "0.20mm Voron", {"Generic PLA", "Generic PETG", "Generic ABS"}}, lookup.fn());
    REQUIRE(missing.has_value());
    CHECK(missing->type == Preset::TYPE_FILAMENT);
    CHECK(missing->name == "Generic PETG");
}

TEST_CASE("Empty print and filament names are not checked", "[PartPlateRows]")
{
    PresetLookup lookup;
    lookup.missing = {""};
    const PrinterSlot slot{"Voron 0.1", "", {"", "Generic PLA"}};
    CHECK_FALSE(missing_slot_preset(slot, lookup.fn()).has_value());
    const std::vector<std::pair<Preset::Type, std::string>> expected{{Preset::TYPE_PRINTER, "Voron 0.1"},
                                                                     {Preset::TYPE_FILAMENT, "Generic PLA"}};
    CHECK(lookup.asked == expected);
}

TEST_CASE("Unloaded slots with plates and missing presets are listed", "[PartPlateRows]")
{
    PlateFixture f(4);
    f.plates.set_printer_slots({PrinterSlot{"Voron 0.2", "0.20mm Voron", {"Generic PLA"}}, PrinterSlot{"Trident", "0.20mm Trident", {}}},
                               PrinterSlot{"Ender 3 V2", "0.20mm Ender", {"Generic PETG"}});
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    REQUIRE(f.plates.set_plate_printer_bed(2, small_bed(1)));
    REQUIRE(f.plates.set_plate_printer_bed(3, small_bed(0)));
    PresetLookup lookup;
    lookup.missing = {"0.20mm Voron", "Generic PETG"};
    // Project printer -1 first, each slot once.
    CHECK(f.plates.slots_missing_preset(1, lookup.fn()) == std::vector<int>{-1, 0});
    CHECK(f.plates.slots_missing_preset(-1, lookup.fn()) == std::vector<int>{0});
    CHECK(f.plates.slots_missing_preset(0, lookup.fn()) == std::vector<int>{-1});
}

TEST_CASE("Active, plate-less, unnamed or complete slots are not listed", "[PartPlateRows]")
{
    PlateFixture f(2);
    REQUIRE(f.plates.set_plate_printer_bed(1, small_bed(0)));
    PresetLookup lookup;
    // Slot 1 has no plates, project printer unnamed.
    lookup.missing = {"Trident", ""};
    CHECK(f.plates.slots_missing_preset(-1, lookup.fn()).empty());
    lookup.missing = {"Voron 0.2"};
    CHECK(f.plates.slots_missing_preset(0, lookup.fn()).empty());
    // An unknown active slot excludes nothing.
    const int active_slot = GENERATE(-2, 7);
    CHECK(f.plates.slots_missing_preset(active_slot, lookup.fn()) == std::vector<int>{0});
    lookup.missing.clear();
    CHECK(f.plates.slots_missing_preset(active_slot, lookup.fn()).empty());
}

namespace {

// One cube on each listed plate.
void put_cubes(PlateFixture& f, const std::vector<int>& plates)
{
    for (int plate : plates) {
        ModelObject* object = f.model.add_object();
        object->add_volume(make_cube(20., 20., 20.));
        ModelInstance* instance = object->add_instance();
        const Vec2d    at       = f.origin(plate) + Vec2d(100., 100.);
        instance->set_offset(Vec3d(at.x(), at.y(), 10.));
    }
    f.plates.reload_all_objects();
}

// Valid result without print errors.
void mark_sliced(PlateFixture& f, int plate)
{
    PrintBase*   print  = nullptr;
    GCodeResult* result = nullptr;
    f.plates.get_plate(plate)->get_print(&print, &result, nullptr);
    REQUIRE(result != nullptr);
    result->toolpath_outside = false;
    f.plates.get_plate(plate)->update_slice_result_valid_state(true);
}

std::function<bool(const PartPlate&)> skip_plates(PlateFixture& f, std::set<int> plates)
{
    return [&f, plates](const PartPlate& plate) {
        for (int i : plates)
            if (&plate == f.plates.get_plate(i))
                return true;
        return false;
    };
}

} // namespace

TEST_CASE("Print all waits for every plate without a skip", "[PartPlateRows]")
{
    PlateFixture f(3);
    put_cubes(f, {0, 1, 2});
    mark_sliced(f, 0);
    mark_sliced(f, 2);
    CHECK_FALSE(f.plates.is_all_slice_results_ready_for_print());
    CHECK_FALSE(f.plates.is_all_slice_results_ready_for_print({}));
    CHECK_FALSE(f.plates.is_all_slice_results_ready_for_print(skip_plates(f, {})));
    mark_sliced(f, 1);
    CHECK(f.plates.is_all_slice_results_ready_for_print());
    CHECK(f.plates.is_all_slice_results_ready_for_print(skip_plates(f, {})));
}

TEST_CASE("Print all ignores an unsliced skipped plate", "[PartPlateRows]")
{
    PlateFixture f(3);
    put_cubes(f, {0, 1, 2});
    mark_sliced(f, 0);
    mark_sliced(f, 2);
    CHECK(f.plates.is_all_slice_results_ready_for_print(skip_plates(f, {1})));
    CHECK_FALSE(f.plates.is_all_slice_results_ready_for_print(skip_plates(f, {0})));
}

TEST_CASE("Skipped plates' results do not enable Print all", "[PartPlateRows]")
{
    PlateFixture f(3);
    put_cubes(f, {1});
    mark_sliced(f, 1);
    CHECK(f.plates.is_all_slice_results_ready_for_print());
    CHECK_FALSE(f.plates.is_all_slice_results_ready_for_print(skip_plates(f, {1})));
    CHECK_FALSE(f.plates.is_all_slice_results_ready_for_print(skip_plates(f, {0, 1, 2})));
}

TEST_CASE("Only plates with sliced G-code select printers", "[PartPlateRows]")
{
    PlateFixture f(1);
    PlateData first, empty, last;
    first.plate_index = 0;
    empty.plate_index = 1;
    last.plate_index  = 2;
    // Sliced file: plates 1 and 3 have G-code.
    first.gcode_file = "Metadata/plate_1.gcode";
    last.gcode_file  = "Metadata/plate_3.gcode";
    PlateDataPtrs plate_data{&first, &empty, &last};
    f.plates.load_from_3mf_structure(plate_data);
    REQUIRE(f.plates.get_plate_count() == 3);

    f.plates.load_printer_beds({PlatePrinterBed{}, small_bed(0), small_bed(1)});
    CHECK(f.plates.gcode_plate_slots() == std::vector<int>{-1, 1});
    // Unknown slot falls back to the project printer.
    f.plates.load_printer_beds({small_bed(7), small_bed(0), small_bed(0)});
    CHECK(f.plates.gcode_plate_slots() == std::vector<int>{-1, 0});
}

TEST_CASE("Projects without G-code select no printers", "[PartPlateRows]")
{
    PlateFixture f(3);
    f.plates.load_printer_beds({PlatePrinterBed{}, small_bed(0), small_bed(1)});
    CHECK(f.plates.gcode_plate_slots().empty());
}

TEST_CASE("A single plate sliced file selects only its printer", "[PartPlateRows]")
{
    PlateFixture f(1);
    PlateData first, sliced, last;
    first.plate_index  = 0;
    sliced.plate_index = 1;
    last.plate_index   = 2;
    // Export plate sliced file: plate 2 only.
    sliced.gcode_file = "Metadata/plate_2.gcode";
    PlateDataPtrs plate_data{&first, &sliced, &last};
    f.plates.load_from_3mf_structure(plate_data);
    REQUIRE(f.plates.get_plate_count() == 3);

    f.plates.load_printer_beds({PlatePrinterBed{}, small_bed(0), small_bed(1)});
    CHECK(f.plates.gcode_plate_slots() == std::vector<int>{0});
    CHECK(plate_slot_order(f.plates.gcode_plate_slots(), -1) == std::vector<int>{0});
    CHECK(plate_slot_order(f.plates.gcode_plate_slots(), 0) == std::vector<int>{0});
    // Other plates keep their slots.
    CHECK(f.plates.get_plate(0)->printer_bed().slot == -1);
    CHECK(f.plates.get_plate(2)->printer_bed().slot == 1);
    // Unknown slot falls back to the project printer.
    f.plates.load_printer_beds({small_bed(0), small_bed(7), small_bed(1)});
    CHECK(f.plates.gcode_plate_slots() == std::vector<int>{-1});
    CHECK(plate_slot_order(f.plates.gcode_plate_slots(), 1) == std::vector<int>{-1});
}

TEST_CASE("Sliced plates load per printer, active printer first", "[PartPlateRows]")
{
    CHECK(plate_slot_order({-1, 1, 0, 1, -1}, 0) == std::vector<int>{0, -1, 1});
    CHECK(plate_slot_order({0, -1, 0}, -1) == std::vector<int>{-1, 0});
    // An active printer without plates loads nothing.
    CHECK(plate_slot_order({1, -1}, 3) == std::vector<int>{1, -1});
    CHECK(plate_slot_order({}, 0).empty());
}

TEST_CASE("Unknown plate slots are still loaded once", "[PartPlateRows]")
{
    const int active = GENERATE(-2, -1, 0, 7);
    const std::vector<int> order = plate_slot_order({7, -5, 7, -5}, active);
    // Each plate's slot appears exactly once.
    CHECK(order.size() == 2);
    CHECK(std::count(order.begin(), order.end(), 7) == 1);
    CHECK(std::count(order.begin(), order.end(), -5) == 1);
}

TEST_CASE("A config's filament colours are decoded", "[PartPlateRows]")
{
    DynamicPrintConfig config;
    config.set_key_value("filament_colour", new ConfigOptionStrings({"#FF0000", "#00ff0080"}));
    const std::vector<ColorRGBA> colours = filament_colours_of(config);
    REQUIRE(colours.size() == 2);
    CHECK(colours[0] == ColorRGBA(1.f, 0.f, 0.f, 1.f));
    CHECK_THAT(colours[1].g(), WithinAbs(1., 1e-6));
    CHECK_THAT(colours[1].a(), WithinAbs(128. / 255., 1e-6));
    // A print's own config works too.
    PrintConfig print;
    print.filament_colour.values = {"#000000", "#0000FF", "#FFFFFF"};
    const std::vector<ColorRGBA> print_colours = filament_colours_of(print);
    REQUIRE(print_colours.size() == 3);
    CHECK(print_colours[1] == ColorRGBA::BLUE());
}

TEST_CASE("Missing or invalid filament colours give none", "[PartPlateRows]")
{
    DynamicPrintConfig config;
    CHECK(filament_colours_of(config).empty());
    const std::string invalid = GENERATE(std::string(), std::string("red"), std::string("#12345"), std::string("#FF00000"));
    config.set_key_value("filament_colour", new ConfigOptionStrings({"#FF0000", invalid}));
    CHECK(filament_colours_of(config).empty());
    config.set_key_value("filament_colour", new ConfigOptionStrings());
    CHECK(filament_colours_of(config).empty());
    // Wrong option type.
    config.set_key_value("filament_colour", new ConfigOptionString("#FF0000"));
    CHECK(filament_colours_of(config).empty());
}

TEST_CASE("Volumes take the plate printer's filament colours", "[PartPlateRows]")
{
    const std::vector<ColorRGBA> active{ColorRGBA(1.f, 1.f, 1.f, 0.5f), ColorRGBA::WHITE()};
    const std::vector<ColorRGBA> own{ColorRGBA::RED(), ColorRGBA(0.f, 1.f, 0.f, 0.25f), ColorRGBA::BLUE()};
    // Filament alphas follow the plate's printer.
    CHECK(plate_volume_colour(active[0], active, own, 1) == ColorRGBA::RED());
    CHECK(plate_volume_colour(active[1], active, own, 2) == own[1]);
    CHECK(plate_volume_colour(active[0], active, own, 3) == ColorRGBA::BLUE());
    // Display alphas stay.
    CHECK(plate_volume_colour(ColorRGBA(1.f, 1.f, 1.f, 0.66f), active, own, 1) == ColorRGBA(1.f, 0.f, 0.f, 0.66f));
    CHECK(plate_volume_colour(ColorRGBA(1.f, 1.f, 1.f, 0.3f), active, own, 2) == ColorRGBA(0.f, 1.f, 0.f, 0.3f));
    CHECK(plate_volume_colour(ColorRGBA::WHITE(), {}, own, 2) == ColorRGBA::GREEN());
}

TEST_CASE("Invalid filament ids use filament 1", "[PartPlateRows]")
{
    const std::vector<ColorRGBA> active{ColorRGBA::WHITE(), ColorRGBA(1.f, 1.f, 1.f, 0.5f)};
    const std::vector<ColorRGBA> own{ColorRGBA(1.f, 0.f, 0.f, 0.25f), ColorRGBA::GREEN()};
    const int invalid = GENERATE(0, -1, 3, std::numeric_limits<int>::max(), std::numeric_limits<int>::min());
    CHECK(plate_volume_colour(ColorRGBA::WHITE(), active, own, invalid) == own[0]);
    CHECK(plate_volume_colour(active[1], active, own, invalid) == ColorRGBA(1.f, 0.f, 0.f, 0.5f));
    // Without own colours the volume stays.
    CHECK(plate_volume_colour(ColorRGBA::YELLOW(), active, {}, 1) == ColorRGBA::YELLOW());
}

TEST_CASE("A slot's filament colours survive a JSON round trip", "[PartPlateRows]")
{
    PrinterSlotsData data;
    data.slots.push_back(PrinterSlot{"Voron 0.1", "0.20mm Voron", {"Generic PLA", "Generic PETG"}});
    data.slots[0].project.set_key_value("filament_colour", new ConfigOptionStrings({"#112233", "#445566"}));

    PrinterSlotsData loaded;
    REQUIRE(printer_slots_from_json(printer_slots_to_json(data), loaded));
    REQUIRE(loaded.slots.size() == 1);
    CHECK(filament_colours_of(loaded.slots[0].project) == filament_colours_of(data.slots[0].project));
    CHECK(filament_colours_of(loaded.slots[0].project).size() == 2);
}

TEST_CASE("Thumbnails redraw only when slot colours change", "[PartPlateRows]")
{
    auto colours = [](std::vector<std::string> values) {
        DynamicPrintConfig config;
        config.set_key_value("filament_colour", new ConfigOptionStrings(std::move(values)));
        return filament_colours_of(config);
    };
    // Same colours in other spellings.
    CHECK(colours({"#FF0000", "#00ff00"}) == colours({"#ff0000", "#00FF00FF"}));
    // Orca compares colours with 0.01 tolerance.
    CHECK(colours({"#FF0000"}) == colours({"#FE0000"}));
    CHECK(colours({"#FF0000"}) != colours({"#FA0000"}));
    CHECK(colours({"#FF0000"}) != colours({"#FF0000", "#00FF00"}));
    // Missing or invalid stored colours redraw.
    const std::string invalid = GENERATE(std::string(), std::string("red"), std::string("#12345"));
    CHECK(colours({invalid}) != colours({"#FF0000"}));
    CHECK(filament_colours_of(DynamicPrintConfig()) != colours({"#FF0000"}));
    CHECK(filament_colours_of(DynamicPrintConfig()) == colours({invalid}));
    // Only slots without valid colours follow the active.
    CHECK(colours({invalid}).empty());
    CHECK(filament_colours_of(DynamicPrintConfig()).empty());
    CHECK_FALSE(colours({"#FF0000"}).empty());
}
