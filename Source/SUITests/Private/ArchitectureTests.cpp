#include "SuiTestUtils.h"
#include "HAL/FileManager.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

/** No global up: gameplay code asks the space frame or uses a ship's own axes. A world up is allowed only in the listed
 *  flat-map fallbacks. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNoGlobalUpTest, "SUI.Architecture.NoGlobalUpInSimControlOrUi", SUI_TEST_FLAGS)
bool FSuiNoGlobalUpTest::RunTest(const FString& Parameters)
{
	const TMap<FString, int32> Allowed = {
		{ TEXT("SUISim/Private/SpaceFrame.cpp"), 6 }, // the flat-world answers (4) and BattleSpace's degenerate fallbacks (2)
		{ TEXT("SUISim/Public/SphereMath.h"), 1 },     // degenerate-case fallback
	};
	const FRegexPattern BareUp(TEXT("FVector::UpVector|FVector\\(\\s*0(\\.0*)?f?\\s*,\\s*0(\\.0*)?f?\\s*,\\s*1(\\.0*)?f?\\s*\\)"));
	const FString SourceRoot = FPaths::ConvertRelativePathToFull(FPaths::GameSourceDir());
	TArray<FString> Problems;
	for (const TCHAR* Module : { TEXT("SUISim"), TEXT("SUIControl"), TEXT("SUIUI") })
	{
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *FPaths::Combine(SourceRoot, Module), TEXT("*.*"), true, false);
		for (const FString& File : Files)
		{
			if (!File.EndsWith(TEXT(".h")) && !File.EndsWith(TEXT(".cpp"))) continue;
			FString Text;
			FFileHelper::LoadFileToString(Text, *File);
			FRegexMatcher Matcher(BareUp, Text);
			int32 Count = 0;
			while (Matcher.FindNext()) ++Count;
			FString Rel = File;
			FPaths::MakePathRelativeTo(Rel, *(SourceRoot + TEXT("/")));
			const int32 Max = Allowed.Contains(Rel) ? Allowed[Rel] : 0;
			if (Count > Max)
			{
				Problems.Add(FString::Printf(TEXT("%s: %d bare world-up uses (allowed %d)"), *Rel, Count, Max));
			}
		}
	}
	for (const FString& P : Problems)
	{
		AddError(TEXT("Use SpaceFrame.LocalUp or the ship's own axes instead of a world up: ") + P);
	}
	return true;
}

/** The simulation must stay engine-free - headless, networkable: its module may not depend on Engine or above. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSimDependenciesTest, "SUI.Architecture.SimulationDoesNotDependOnEngine", SUI_TEST_FLAGS)
bool FSuiSimDependenciesTest::RunTest(const FString& Parameters)
{
	const FString SourceRoot = FPaths::ConvertRelativePathToFull(FPaths::GameSourceDir());
	const TMap<FString, TArray<FString>> Forbidden = {
		{ TEXT("SUICore"), { TEXT("\"CoreUObject\""), TEXT("\"Engine\""), TEXT("\"SUIData\""), TEXT("\"SUISim\"") } },
		{ TEXT("SUIData"), { TEXT("\"Engine\""), TEXT("\"SUISim\""), TEXT("\"SUIPresentation\"") } },
		{ TEXT("SUISim"), { TEXT("\"Engine\""), TEXT("\"SUIPresentation\""), TEXT("\"SUIControl\""), TEXT("\"SUIUI\""), TEXT("\"SUIGame\"") } },
		{ TEXT("SUIPresentation"), { TEXT("\"SUIControl\""), TEXT("\"SUIUI\""), TEXT("\"SUIGame\"") } },
		{ TEXT("SUIControl"), { TEXT("\"SUIUI\""), TEXT("\"SUIGame\"") } },
		{ TEXT("SUIUI"), { TEXT("\"SUIGame\"") } },
	};
	for (const auto& Pair : Forbidden)
	{
		FString BuildCs;
		const FString Path = FPaths::Combine(SourceRoot, Pair.Key, Pair.Key + TEXT(".Build.cs"));
		if (!TestTrue(FString::Printf(TEXT("%s.Build.cs exists"), *Pair.Key), FFileHelper::LoadFileToString(BuildCs, *Path))) continue;
		for (const FString& Dep : Pair.Value)
		{
			TestFalse(FString::Printf(TEXT("%s must not depend on %s"), *Pair.Key, *Dep), BuildCs.Contains(Dep));
		}
	}
	return true;
}

#endif
