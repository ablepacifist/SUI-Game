#include "SuiTestUtils.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "SuiOutline.h"
#include "SuiUnitActor.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Green for our side, red for the rest, a highlight for the selection and lock, nothing when off or dead. Every model
// part writes the stencil and it survives a visual swap.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiOutlineRuleTest, "SUI.Outlines.GreenForUsRedForThemHighlightsAndOffClearsEverything", SUI_TEST_FLAGS)
bool FSuiOutlineRuleTest::RunTest(const FString& Parameters)
{
	using namespace SuiOutline;
	TestEqual(TEXT("Ours: green."), StencilFor(true, true, Rep, Rep, false), static_cast<uint8>(Friendly));
	TestEqual(TEXT("Theirs: red."), StencilFor(true, true, Sep, Rep, false), static_cast<uint8>(Enemy));
	TestEqual(TEXT("The selected friendly is highlighted."), StencilFor(true, true, Rep, Rep, true), static_cast<uint8>(FriendlyHighlight));
	TestEqual(TEXT("The locked enemy is highlighted."), StencilFor(true, true, Sep, Rep, true), static_cast<uint8>(EnemyHighlight));
	TestEqual(TEXT("Seen from the other side, the colours swap."), StencilFor(true, true, Rep, Sep, false), static_cast<uint8>(Enemy));
	TestEqual(TEXT("Off clears every outline."), StencilFor(false, true, Rep, Rep, true), static_cast<uint8>(None));
	TestEqual(TEXT("Dead ships lose their outline."), StencilFor(true, false, Sep, Rep, false), static_cast<uint8>(None));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiOutlineActorTest, "SUI.Outlines.EveryModelPrimitiveWritesTheStencilAndKeepsItOnRebind", SUI_TEST_FLAGS)
bool FSuiOutlineActorTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("SuiOutlineTest"));
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());

	const FShipDefinition& Definition = Ship(TEXT("ship.frigate.lancer"));
	const FVisualSetDefinition* Set = Content().Find<FVisualSetDefinition>(TEXT("visualset.greybox"));
	const FVisualEntry* Entry = Set ? Set->FindEntry(Definition.VisualKey) : nullptr;
	TestNotNull(TEXT("The greybox set has the frigate."), Entry);

	ASuiUnitActor* Actor = World->SpawnActor<ASuiUnitActor>();
	Actor->BindVisual(Definition, Entry, nullptr);
	TestTrue(TEXT("The greybox built its model."), Actor->GetModelPrimitives().Num() > 0);

	auto AllHave = [&](uint8 Value)
	{
		for (const UPrimitiveComponent* P : Actor->GetModelPrimitives())
		{
			if (!P || P->bRenderCustomDepth != (Value != 0) || (Value != 0 && P->CustomDepthStencilValue != Value)) return false;
		}
		return true;
	};
	TestTrue(TEXT("No outline until one is set."), AllHave(0));
	Actor->SetOutlineStencil(SuiOutline::Enemy);
	TestTrue(TEXT("Every primitive writes the enemy stencil."), AllHave(SuiOutline::Enemy));
	Actor->BindVisual(Definition, nullptr, nullptr); // a visual swap rebuilds the model
	TestTrue(TEXT("A rebuilt model keeps the outline."), AllHave(SuiOutline::Enemy));
	Actor->SetOutlineStencil(SuiOutline::None);
	TestTrue(TEXT("None stops custom depth."), AllHave(0));

	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif
