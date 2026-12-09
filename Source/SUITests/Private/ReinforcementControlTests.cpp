#include "SuiTestUtils.h"
#include "SuiReinforcement.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	const TCHAR* Lancer = TEXT("ship.frigate.lancer");

	/** The player's first drop-zone centre on the authored round map, or false when the map is missing. */
	bool RepZoneCentre(FSimWorld& World, FVector& OutCentre)
	{
		const FBattleMapDefinition* Map = Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet02"));
		if (!Map) return false;
		World.Match.Begin(*Map);
		const FBattleSide* Side = World.Reinforcements.GetSide(Rep);
		if (!Side || Side->DropZones.Num() == 0) return false;
		OutCentre = Side->DropZones[0].Center;
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlacementMarkerTest, "SUI.ReinforcementControl.MarkerGreenInsideRedOutside", SUI_TEST_FLAGS)
bool FSuiPlacementMarkerTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FVector Centre;
	if (!TestTrue(TEXT("round battle map configured"), RepZoneCentre(World, Centre))) return false;

	FSuiReinforcement R(World);
	R.SetPlayerFaction(Rep);
	R.BeginPlacement(FName(Lancer));
	TestTrue(TEXT("placing started"), R.IsPlacing());
	TestEqual(TEXT("display name resolves"), R.DisplayName(FName(Lancer)), Ship(Lancer).GetDisplayName());

	R.UpdateMarker(Centre);
	TestTrue(TEXT("has a marker"), R.HasMarker());
	TestTrue(TEXT("inside the drop zone is allowed (green)"), R.IsMarkerOk());

	R.UpdateMarker(-Centre); // the far side of the planet: in neither zone
	TestFalse(TEXT("far outside is refused (red)"), R.IsMarkerOk());

	// Height: raising the marker off the zone's mid-plane stays allowed while inside the drop sphere, refused beyond it.
	const double Radius = World.Reinforcements.GetSide(Rep)->DropZones[0].Radius;
	const FVector Up = World.SpaceFrame.LocalUp(Centre);
	R.UpdateMarker(Centre + Up * (Radius * 0.5));
	TestTrue(TEXT("raised but still inside the sphere is allowed"), R.IsMarkerOk());
	R.UpdateMarker(Centre + Up * (Radius * 2.0));
	TestFalse(TEXT("raised beyond the sphere is refused"), R.IsMarkerOk());

	R.CancelPlacement();
	TestFalse(TEXT("cancel clears placement"), R.IsPlacing());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlacementDropTest, "SUI.ReinforcementControl.DropQueuesOneCommandAndConsumesStock", SUI_TEST_FLAGS)
bool FSuiPlacementDropTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FVector Centre;
	if (!TestTrue(TEXT("round battle map configured"), RepZoneCentre(World, Centre))) return false;

	FSuiReinforcement R(World);
	R.SetPlayerFaction(Rep);
	const int32 StockBefore = World.Reinforcements.StockRemaining(Rep, FName(Lancer));
	const int32 PendingBefore = World.Commands.PendingCount();
	TestTrue(TEXT("some stock to call in"), StockBefore != 0);

	R.BeginPlacement(FName(Lancer));
	TestTrue(TEXT("accepted inside the zone"), R.RequestDrop(FName(Lancer), Centre) == EReinforceResult::Accepted);
	TestEqual(TEXT("exactly one command queued"), World.Commands.PendingCount(), PendingBefore + 1);

	World.Step(); // dispatches the reinforce command
	TestEqual(TEXT("stock went down by one"), World.Reinforcements.StockRemaining(Rep, FName(Lancer)), StockBefore - 1);

	bool bArriving = false;
	for (const FSimUnit* Unit : World.GetUnits())
	{
		if (Unit->FactionId == Rep && Unit->Definition && Unit->Definition->Id == FName(Lancer) && Unit->ArrivalPhase == EArrivalPhase::InHyperspace) bArriving = true;
	}
	TestTrue(TEXT("a Lancer streaks in from hyperspace"), bArriving);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlacementOutsideTest, "SUI.ReinforcementControl.OutsideZoneRefusedNoCommand", SUI_TEST_FLAGS)
bool FSuiPlacementOutsideTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FVector Centre;
	if (!TestTrue(TEXT("round battle map configured"), RepZoneCentre(World, Centre))) return false;

	FSuiReinforcement R(World);
	R.SetPlayerFaction(Rep);
	const int32 PendingBefore = World.Commands.PendingCount();
	R.BeginPlacement(FName(Lancer));
	TestTrue(TEXT("refused outside the zone"), R.RequestDrop(FName(Lancer), -Centre) == EReinforceResult::OutsideDropZone);
	TestEqual(TEXT("no command queued"), World.Commands.PendingCount(), PendingBefore);
	TestTrue(TEXT("the refusal is explained in the message"), R.GetLastMessage().Contains(TEXT("outside")));
	return true;
}

#endif
