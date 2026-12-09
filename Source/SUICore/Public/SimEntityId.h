#pragma once

#include "CoreMinimal.h"

/** Type-safe identifier for every simulation entity - ships, squadrons, projectiles. 0 = invalid. */
struct FSimEntityId
{
	int32 Value = 0;

	constexpr FSimEntityId() = default;
	explicit constexpr FSimEntityId(int32 InValue) : Value(InValue) {}

	static constexpr FSimEntityId Invalid() { return FSimEntityId(); }

	bool IsValid() const { return Value > 0; }

	bool operator==(const FSimEntityId& Other) const { return Value == Other.Value; }
	bool operator!=(const FSimEntityId& Other) const { return Value != Other.Value; }
	bool operator<(const FSimEntityId& Other) const { return Value < Other.Value; }

	friend uint32 GetTypeHash(const FSimEntityId& Id) { return ::GetTypeHash(Id.Value); }

	FString ToString() const { return FString::Printf(TEXT("SimEntity(%d)"), Value); }
};

/** Hands out unique entity IDs, starting at 1. One per simulation world. */
struct FEntityRegistry
{
	int32 NextId = 1;

	FSimEntityId Allocate() { return FSimEntityId(NextId++); }
	void Reset() { NextId = 1; }
};
