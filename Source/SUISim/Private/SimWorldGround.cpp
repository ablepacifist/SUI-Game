#include "SimWorld.h"
#include "HAL/PlatformTime.h"
#include "Math/RotationMatrix.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SUISimModule.h"
#include "SpacePlanner.h"
#include "SphereMath.h"

void FSimWorld::SurfaceStructurePose(const FCelestialBody& Body, const FSurfaceSite& Site, const FSurfaceStructure& Structure,
                                     const FShipDefinition& Definition, FVector& OutPosition, FQuat& OutRotation)
{
	// Walk the offset along the surface: north raises the latitude, east the longitude.
	const double R = FMath::Max(1.0, static_cast<double>(Body.Radius));
	const double Latitude = Site.LatitudeDeg + FMath::RadiansToDegrees(Structure.NorthMeters / R);
	const double CosLat = FMath::Max(0.05, FMath::Cos(FMath::DegreesToRadians(Latitude)));
	const double Longitude = Site.LongitudeDeg + FMath::RadiansToDegrees(Structure.EastMeters / (R * CosLat));
	// The base sits on the ground, so the centre is half its height up along the local up.
	OutPosition = FSpaceFrame::SurfaceToWorld(Body, Latitude, Longitude, Definition.HeightMeters * 0.5);
	const FVector Up = (OutPosition - Body.Position).GetSafeNormal();
	const FVector North = SphereMath::ProjectOnPlaneSafe(Body.GetOrientation().RotateVector(FVector::ZAxisVector), Up);
	const FQuat FacingNorth = SphereMath::SafeLookRotation(North, Up);
	OutRotation = (FQuat(Up, FMath::DegreesToRadians(-Structure.HeadingDeg)) * FacingNorth).GetNormalized();
}

int32 FSimWorld::SpawnSurfaceStructures()
{
	int32 Placed = 0;
	for (const FCelestialBody& Body : SpaceFrame.GetBodies())
	{
		if (Body.bOrbiting) { if (Body.SurfaceSites.Num() > 0) UE_LOG(LogSUISim, Warning, TEXT("Body '%s' orbits: its surface sites are not placed."), *Body.Id.ToString()); continue; }
		for (const FSurfaceSite& Site : Body.SurfaceSites)
		{
			for (const FSurfaceStructure& Structure : Site.Structures)
			{
				const FShipDefinition* Definition = Content.Find<FShipDefinition>(Structure.DefinitionId);
				if (Definition == nullptr)
				{
					UE_LOG(LogSUISim, Error, TEXT("Surface site '%s': unknown structure '%s'."), *Site.Id.ToString(), *Structure.DefinitionId.ToString());
					continue;
				}
				FVector Position;
				FQuat Rotation;
				SurfaceStructurePose(Body, Site, Structure, *Definition, Position, Rotation);
				if (FSimUnit* Unit = SpawnUnit(*Definition, Structure.FactionId, Position, Rotation))
				{
					Unit->PopulationCost = 0; // placed by the map, not called in
					++Placed;
				}
			}
		}
	}
	return Placed;
}

bool FSimWorld::IsGroundSite(FSimEntityId Id) const
{
	return Id.IsValid() && GroundSites.ContainsByPredicate([Id](const FGroundSite& Site) { return Site.AnchorId == Id; });
}

FSimEntityId FSimWorld::FindGroundSite(const FVector& WorldPoint) const
{
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	for (const FGroundSite& Site : GroundSites)
	{
		const FSimUnit* Unit = FindUnit(Site.AnchorId);
		if (Unit == nullptr || !Bodies.IsValidIndex(Site.BodyIndex)) continue;
		const FCelestialBody& Body = Bodies[Site.BodyIndex];
		const FVector ToP = WorldPoint - Body.Position;
		if (ToP.Size() > Body.Radius + 2000.0) continue; // up in the sky, not at the site
		// Distance along the surface from the site's centre.
		const double Cos = FVector::DotProduct(ToP.GetSafeNormal(), (Unit->Position - Body.Position).GetSafeNormal());
		if (FMath::Acos(FMath::Clamp(Cos, -1.0, 1.0)) * Body.Radius <= Site.Radius) return Site.AnchorId;
	}
	return FSimEntityId::Invalid();
}

FSimEntityId FSimWorld::FindOrCreateGroundSite(const FVector& WorldPoint, double Radius)
{
	if (const FSimEntityId Existing = FindGroundSite(WorldPoint); Existing.IsValid()) return Existing;
	double Altitude = 0.0;
	const int32 BodyIndex = SpaceFrame.NearestBody(WorldPoint, Altitude);
	if (BodyIndex < 0 || Altitude > 2000.0) return FSimEntityId::Invalid();
	const FCelestialBody& Body = SpaceFrame.GetBodies()[BodyIndex];
	if (Body.bOrbiting) return FSimEntityId::Invalid(); // a site can't ride an orbit yet

	// Landing near one of the map's outposts joins its fight: centre the site on the outpost and make it big enough to
	// take in the landing spot.
	FVector Where = WorldPoint;
	for (const FSurfaceSite& Outpost : Body.SurfaceSites)
	{
		const FVector At = FSpaceFrame::SurfaceToWorld(Body, Outpost.LatitudeDeg, Outpost.LongitudeDeg, 0.0);
		const double Cos = FVector::DotProduct((WorldPoint - Body.Position).GetSafeNormal(), (At - Body.Position).GetSafeNormal());
		const double Reach = static_cast<double>(Outpost.Radius) + OutpostApproach;
		if (FMath::Acos(FMath::Clamp(Cos, -1.0, 1.0)) * Body.Radius > Reach) continue;
		Where = At;
		Radius = FMath::Max(Radius, Reach + 100.0);
		break;
	}
	Radius = FMath::Min(Radius, Body.Radius * 0.45); // the floor formula only holds well inside the radius

	// The site's frame: centre on the surface below the point, up away from the body, X toward north.
	const FVector Up = (Where - Body.Position).GetSafeNormal();
	const FVector Centre = Body.Position + Up * Body.Radius;
	const FVector North = SphereMath::ProjectOnPlaneSafe(Body.GetOrientation().RotateVector(FVector::ZAxisVector), Up);
	const FQuat Rotation = SphereMath::SafeLookRotation(North, Up);

	FGroundSite Site;
	Site.BodyIndex = BodyIndex;
	Site.Radius = Radius;
	Site.AnchorDefinition = MakeUnique<FShipDefinition>();
	Site.AnchorDefinition->Id = TEXT("ship.site.ground");
	Site.AnchorDefinition->DisplayName = FString::Printf(TEXT("surface of %s"), *Body.Id.ToString());
	Site.AnchorDefinition->ShipClass = EShipClass::Structure;
	Site.AnchorDefinition->bAnchorOnly = true;
	Site.AnchorDefinition->LengthMeters = Site.AnchorDefinition->WidthMeters = Site.AnchorDefinition->HeightMeters = 1.f;
	Site.AnchorDefinition->BaseHull = 1.f;
	Site.AnchorDefinition->BaseShields = 0.f;
	Site.AnchorDefinition->HangarCapacity = 0;
	Site.Layout = MakeUnique<FInteriorLayoutDefinition>();
	Site.Layout->Id = TEXT("interior.ground");
	Site.Layout->bOpenGround = true;
	FInteriorRoom Ground;
	Ground.RoomId = TEXT("ground");
	Ground.Center = FVector::ZeroVector;
	Ground.Extent = FVector(Radius, Radius, 50.0);
	Site.Layout->Rooms.Add(Ground);
	Site.Layout->SpawnPoints.Add(FVector::ZeroVector);

	// The anchor is a unit that can be looked up, but it's never in Active, so it is never stepped, hit, targeted, selected
	// or shown on the radar.
	FSimUnit* Anchor = Storage.Add_GetRef(MakeUnique<FSimUnit>(*this)).Get();
	Anchor->Initialize(Entities.Allocate(), *Site.AnchorDefinition, NAME_None, Centre, Rotation);
	Anchor->bHitVolumeEnabled = false;
	ById.Add(Anchor->Id, Anchor);
	Site.AnchorId = Anchor->Id;

	FInteriorWorld* Area = Interiors.Add(Anchor->Id, MakeUnique<FInteriorWorld>(*Site.Layout, Anchor->Id)).Get();
	Area->SetGroundSphere(Body.Radius);
	GroundSites.Add(MoveTemp(Site));

	FUnitSpawnedEvent Event;
	Event.EntityId = Anchor->Id;
	Event.DefinitionId = Anchor->Definition->Id;
	Event.FactionId = NAME_None;
	Event.Position = Anchor->Position;
	Event.Rotation = Anchor->Rotation;
	Event.Tick = Clock.CurrentTick;
	Events.OnUnitSpawned.Broadcast(Event);
	return Anchor->Id;
}

void FSimWorld::RefreshGroundObstacles(FInteriorWorld& Site, const FSimUnit& Anchor) const
{
	// Anything standing on the ground in the site - a landed craft, a structure - is a footprint nobody walks into.
	// Ships above head height don't count.
	const double SiteR = Site.GetLayout().Rooms.Num() > 0 ? Site.GetLayout().Rooms[0].Extent.X : 0.0;
	TArray<FInteriorWorld::FObstacle> Obstacles;
	for (const FSimUnit* Unit : Active)
	{
		if (Unit == nullptr || !Unit->IsAlive() || !Unit->bHitVolumeEnabled || Unit->Definition == nullptr) continue;
		const FVector Local = Anchor.InverseTransformPoint(Unit->Position);
		if (FVector2D(Local.X, Local.Y).Size() > SiteR + Unit->BoundingRadius()) continue;
		FVector Min, Max;
		Unit->Definition->PartBounds(Min, Max);
		double Lowest = TNumericLimits<double>::Max();
		for (int32 c = 0; c < 8; ++c)
		{
			const FVector Corner((c & 1) ? Max.X : Min.X, (c & 2) ? Max.Y : Min.Y, (c & 4) ? Max.Z : Min.Z);
			Lowest = FMath::Min(Lowest, Anchor.InverseTransformPoint(Unit->TransformPoint(Corner)).Z);
		}
		if (Lowest > Site.FloorAt(Local.X, Local.Y) + 3.0) continue; // above head height
		const FVector C = Anchor.InverseTransformPoint(Unit->TransformPoint((Min + Max) * 0.5));
		const FVector F = Anchor.InverseTransformDirection(Unit->Forward());
		FInteriorWorld::FObstacle Obstacle;
		Obstacle.Center = FVector2D(C.X, C.Y);
		Obstacle.Half = FVector2D((Max.X - Min.X) * 0.5, (Max.Y - Min.Y) * 0.5);
		Obstacle.YawDegrees = FMath::RadiansToDegrees(FMath::Atan2(F.Y, F.X));
		Obstacles.Add(Obstacle);
	}
	Site.SetObstacles(MoveTemp(Obstacles));
}

void FSimWorld::RefreshPlanetaryShields()
{
	PlanetaryShields.Reset();
	for (const FSimUnit* Unit : Active)
	{
		if (Unit == nullptr || !Unit->IsAlive() || Unit->Definition == nullptr || Unit->Definition->PlanetaryShieldRadius <= 0.f || Unit->FactionId.IsNone()) continue;
		if (Unit->bShieldLowered) continue; // lowered at its console
		FPlanetaryShield Shield;
		Shield.GeneratorId = Unit->Id;
		Shield.Center = Unit->Position - Unit->Rotation.RotateVector(FVector::ZAxisVector) * (Unit->Definition->HeightMeters * 0.5); // its base
		Shield.Radius = Unit->Definition->PlanetaryShieldRadius;
		Shield.Owner = Unit->FactionId;
		PlanetaryShields.Add(Shield);
	}
}

bool FSimWorld::ShieldStopsShot(const FVector& From, const FVector& Step, double& OutDistance, int32& OutIndex) const
{
	OutIndex = INDEX_NONE;
	OutDistance = TNumericLimits<double>::Max();
	const double Length = Step.Size();
	if (Length < 1e-6) return false;
	for (int32 i = 0; i < PlanetaryShields.Num(); ++i)
	{
		const FPlanetaryShield& Shield = PlanetaryShields[i];
		// Whoever fired it, a shot from outside stops on the dome. One fired from under it gets out.
		if (FVector::DistSquared(From, Shield.Center) <= Shield.Radius * Shield.Radius) continue;
		double TNear, TFar;
		if (!SphereMath::RayHitSphere(From, Step, Shield.Center, Shield.Radius, TNear, TFar) || TNear < 0.0 || TNear > Length) continue;
		if (TNear < OutDistance) { OutDistance = TNear; OutIndex = i; }
	}
	return OutIndex != INDEX_NONE;
}

bool FSimWorld::IsUnderEnemyShield(FName Faction, const FVector& Point) const
{
	for (const FPlanetaryShield& Shield : PlanetaryShields)
	{
		if (Shield.Owner != Faction && FVector::DistSquared(Point, Shield.Center) < Shield.Radius * Shield.Radius) return true;
	}
	return false;
}

void FSimWorld::KeepHostilesOutOfShields()
{
	// An enemy ship that would cross into a dome this tick is held outside it and loses its inward speed. One already
	// under a dome - the dome came up around it, or changed hands - is free to move and leave.
	for (const FPlanetaryShield& Shield : PlanetaryShields)
	{
		for (FSimUnit* Unit : Active)
		{
			if (Unit == nullptr || !Unit->IsAlive() || Unit->IsStructure() || Unit->FactionId.IsNone() || Unit->FactionId == Shield.Owner || Unit->IsDockingOrDocked()) continue;
			const double Keep = Shield.Radius + static_cast<double>(Unit->BoundingRadius());
			const FVector D = Unit->Position - Shield.Center;
			const double Distance = D.Size();
			if (Distance >= Keep) continue;
			if (FVector::Dist(Unit->PreviousPosition, Shield.Center) < Keep - 1e-3) continue; // already under it
			const FVector Out = Distance > 1e-6 ? D / Distance : (Unit->PreviousPosition - Shield.Center).GetSafeNormal();
			Unit->Position = Shield.Center + Out * Keep;
			Unit->Motor.KillInwardVelocity(Out);
		}
	}
}

void FSimWorld::RefreshGroundObjectives(FInteriorWorld& Site, const FSimUnit& Anchor)
{
	const double SiteR = Site.GetLayout().Rooms.Num() > 0 ? Site.GetLayout().Rooms[0].Extent.X : 0.0;
	const FTroopDefinition* Marine = Content.Find<FTroopDefinition>(TEXT("troop.marine"));
	TArray<FInteriorWorld::FCapturePoint> Points;
	for (FSimUnit* Unit : Active)
	{
		if (Unit == nullptr || !Unit->IsAlive() || Unit->Definition == nullptr || !Unit->Definition->IsCapturable() || Unit->FactionId.IsNone()) continue;
		const FVector At = Anchor.InverseTransformPoint(Unit->TransformPoint(Unit->Definition->CapturePointLocal()));
		if (FVector2D(At.X, At.Y).Size() > SiteR * 0.95) continue; // not in this site
		FInteriorWorld::FCapturePoint Point;
		Point.StructureId = Unit->Id;
		Point.Center = FVector2D(At.X, At.Y);
		Point.Radius = Unit->Definition->CaptureRadiusMeters();
		Point.Owner = Unit->FactionId;
		Point.bShieldConsole = Unit->Definition->PlanetaryShieldRadius > 0.f;
		Points.Add(Point);
		// Its guards turn out on its capture point the first time a fight opens around it.
		if (!Unit->bGarrisonDeployed && Marine != nullptr)
		{
			Unit->bGarrisonDeployed = true;
			const int32 Count = Unit->Definition->GarrisonTroops;
			for (int32 i = 0; i < Count; ++i)
			{
				const double A = (Count > 1 ? static_cast<double>(i) / Count : 0.0) * 2.0 * UE_DOUBLE_PI;
				const double Ring = Count > 1 ? Point.Radius * 0.4 : 0.0;
				FVector Post(At.X + FMath::Cos(A) * Ring, At.Y + FMath::Sin(A) * Ring, 0.0);
				for (int32 Try = 1; Try < 6 && !Site.IsWalkable(Post); ++Try) Post = FVector(At.X + FMath::Cos(A) * (Ring + Try * 2.0), At.Y + FMath::Sin(A) * (Ring + Try * 2.0), 0.0);
				Site.SpawnTroop(Entities.Allocate(), *Marine, Unit->FactionId, Post, EInteriorBehaviour::Guard);
			}
		}
	}
	Site.SetCapturePoints(MoveTemp(Points));
}

FInteriorWorld* FSimWorld::DisembarkOnSurface(FSimUnit& Craft, FName Faction, int32 PartySize, bool bPossessFirst)
{
	if (!Craft.IsAlive() || Craft.Definition == nullptr) return nullptr;
	const FSimEntityId SiteId = FindOrCreateGroundSite(Craft.Position);
	FInteriorWorld* Ground = GetInterior(SiteId);
	const FSimUnit* Anchor = FindUnit(SiteId);
	if (Ground == nullptr || Anchor == nullptr) return nullptr;
	const FTroopDefinition* Marine = Content.Find<FTroopDefinition>(TEXT("troop.marine"));
	if (Marine == nullptr) return Ground;
	RefreshGroundObstacles(*Ground, *Anchor); // the craft is a footprint now, so nobody gets out inside it
	RefreshGroundObjectives(*Ground, *Anchor);
	if (Craft.bSquadDeployed) PartySize = 1; // the squad is already out, only the pilot gets out
	Craft.bSquadDeployed = true;

	// On the craft's right, a few metres clear of the hull, in rows of four facing away from it.
	const FVector CraftL = Anchor->InverseTransformPoint(Craft.Position);
	FVector Side = Anchor->InverseTransformDirection(Craft.Right());
	Side.Z = 0.0;
	Side = Side.IsNearlyZero() ? FVector::YAxisVector : Side.GetSafeNormal();
	const FVector Along(-Side.Y, Side.X, 0.0);
	const double Clear = Craft.Definition->WidthMeters * 0.5 + 4.0;
	const FVector Base = FVector(CraftL.X, CraftL.Y, 0.0) + Side * Clear;
	const double FaceYaw = FMath::RadiansToDegrees(FMath::Atan2(Side.Y, Side.X));
	FInteriorUnit* First = nullptr;
	for (int32 i = 0; i < PartySize; ++i)
	{
		const FVector Slot = Base + Along * ((i % 4 - 1.5) * 2.5) + Side * ((i / 4) * 2.5);
		FVector Post = Slot;
		for (int32 Try = 1; Try < 8 && !Ground->IsWalkable(Post); ++Try) Post = Slot + Side * (Try * 2.0); // step past whatever is there
		FInteriorUnit* Target = Ground->SpawnTroop(Entities.Allocate(), *Marine, Faction, Post, EInteriorBehaviour::Guard);
		if (Target == nullptr) continue;
		Target->FacingYawDegrees = Target->PreviousFacingYawDegrees = Target->IntentYawDegrees = FaceYaw;
		if (First == nullptr) First = Target;
	}
	Craft.UnloadBoardingParty();
	if (bPossessFirst && First != nullptr)
	{
		if (FInteriorUnit* Current = Ground->GetPlayerAvatar()) Ground->SetUnitPlayerControlled(Current->Id, false);
		Ground->SetUnitPlayerControlled(First->Id, true);
	}
	return Ground;
}

bool FSimWorld::EmbarkFromSurface(FSimEntityId SiteId, FSimEntityId TroopId, FSimUnit& Craft)
{
	FInteriorWorld* Ground = GetInterior(SiteId);
	const FSimUnit* Anchor = FindUnit(SiteId);
	if (!IsGroundSite(SiteId) || Ground == nullptr || Anchor == nullptr || !Craft.IsAlive()) return false;
	const FInteriorUnit* Target = Ground->FindAvatar(TroopId);
	if (Target == nullptr || !Target->bAlive) return false;
	const double FromHull = FVector::Dist(Anchor->TransformPoint(Target->Position), Craft.Position) - static_cast<double>(Craft.BoundingRadius());
	if (FromHull > EmbarkReach) return false;
	Ground->RemoveAvatar(TroopId);
	return true;
}

double FSimWorld::SurfaceGravityOf(const FCelestialBody& Body) const
{
	if (Body.SurfaceGravity > 0.f) return Body.SurfaceGravity; // authored
	// From size: at uniform density the pull grows with the radius.
	const FCombatRulesDefinition& CombatRules = Rules();
	const double Scale = static_cast<double>(Body.Radius) / FMath::Max(1.0, static_cast<double>(CombatRules.GravityReferenceRadius));
	return FMath::Min(static_cast<double>(CombatRules.GravitySurfaceAccel) * Scale, static_cast<double>(CombatRules.GravityMaxSurfaceAccel));
}

double FSimWorld::GravityPullTopOf(const FCelestialBody& Body) const
{
	if (Body.GravityPullAltitude > 0.f) return Body.GravityPullAltitude; // authored
	return FMath::Max(1.0, static_cast<double>(Rules().GravityPullRadiusFraction) * Body.Radius);
}

FVector FSimWorld::GravityAt(const FVector& Position) const
{
	// Every body's pull adds up. No bodies means no gravity.
	FVector Total = FVector::ZeroVector;
	for (const FCelestialBody& Body : SpaceFrame.GetBodies())
	{
		const FVector ToCentre = Body.Position - Position;
		const double Distance = ToCentre.Size();
		if (Distance < 1e-3) continue; // no down at the exact centre
		const double Radius = Body.Radius;
		const double Top = GravityPullTopOf(Body);
		const double Altitude = Distance - Radius;
		if (Altitude >= Top) continue; // above the pull
		// Full at the surface, inverse-square with distance, fading out toward the top of the pull.
		const double InverseSquare = Altitude > 0.0 ? FMath::Square(Radius / Distance) : 1.0;
		const double Fade = FMath::Clamp((Top - Altitude) / Top, 0.0, 1.0);
		Total += ToCentre / Distance * (SurfaceGravityOf(Body) * InverseSquare * Fade);
	}
	return Total;
}

// --- Gravity wells ---

double FSimWorld::GravityWellRadiusOf(const FCelestialBody& Body) const
{
	if (Body.GravityWellRadius > 0.f) return FMath::Max(static_cast<double>(Body.GravityWellRadius), static_cast<double>(Body.Radius)); // authored
	return static_cast<double>(Body.Radius) * FMath::Max(1.0, static_cast<double>(Rules().GravityWellRadii));
}

double FSimWorld::GravityWellDepthAt(const FVector& Position) const
{
	// 1 inside a well, easing to 0 over a ramp past its edge. The deepest well counts.
	const double Ramp = FMath::Max(0.01, static_cast<double>(Rules().CruiseRampFraction));
	auto DepthIn = [Ramp](double Distance, double WellRadius)
	{
		if (Distance <= WellRadius) return 1.0;
		const double Past = (Distance - WellRadius) / (WellRadius * Ramp);
		return Past >= 1.0 ? 0.0 : 1.0 - Past * Past * (3.0 - 2.0 * Past);
	};
	double Depth = 0.0;
	for (const FCelestialBody& Body : SpaceFrame.GetBodies())
	{
		Depth = FMath::Max(Depth, DepthIn(FVector::Distance(Position, Body.Position), GravityWellRadiusOf(Body)));
		if (Depth >= 1.0) return 1.0;
	}
	for (const FSimUnit* Ship : WellShips)
	{
		Depth = FMath::Max(Depth, DepthIn(FVector::Distance(Position, Ship->Position), Ship->Definition->GravityWellRadius));
		if (Depth >= 1.0) return 1.0;
	}
	return Depth;
}

double FSimWorld::CruiseMultiplierAt(const FVector& Position) const
{
	// Only round maps, where planets set the up, have open space to cruise through. Flat maps keep their old speeds.
	if (!SpaceFrame.HasFrameBody()) return 1.0;
	const double Cruise = FMath::Max(1.0, static_cast<double>(Rules().CruiseSpeedMultiplier));
	return FMath::Lerp(Cruise, 1.0, GravityWellDepthAt(Position));
}

int32 FSimWorld::GravityWellBodyAt(const FVector& Position) const
{
	int32 Best = INDEX_NONE;
	double BestRadius = TNumericLimits<double>::Max();
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	for (int32 i = 0; i < Bodies.Num(); ++i)
	{
		const double WellRadius = GravityWellRadiusOf(Bodies[i]);
		if (WellRadius < BestRadius && FVector::DistSquared(Position, Bodies[i].Position) <= WellRadius * WellRadius)
		{
			Best = i;
			BestRadius = WellRadius;
		}
	}
	return Best;
}
