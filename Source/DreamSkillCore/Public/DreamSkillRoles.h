// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DreamSkillRoles.generated.h"

class AActor;
struct FDreamSkillActionHandle;

UENUM(BlueprintType)
enum class EDreamSkillRoleKind : uint8 { Object, Component, Asset, Socket, WorldPoint, Collection, Temporary };

UENUM(BlueprintType)
enum class EDreamSkillRoleTiming : uint8
{
	// UE_Moon binds the raw UEnum names to AngelScript, where Cast is reserved.
	OnCast = 0 UMETA(DisplayName = "Cast"),
	Release = 1,
	Hit = 2,
	Continuous = 3,
#if CPP
	// Keep existing C++ callers and the authored "Timing = Cast" spelling.
	Cast = OnCast,
#endif
};

UENUM(BlueprintType)
enum class EDreamSkillRoleLoss : uint8 { Abort, Release, Continue };

UENUM(BlueprintType)
enum class EDreamSkillRoleAccess : uint8 { Read, Write };

/** Visibility of results. Resolution always belongs to the authority. */
UENUM(BlueprintType)
enum class EDreamSkillRoleScope : uint8 { Authority, Owner, Everyone };

USTRUCT(BlueprintType)
struct DREAMSKILLCORE_API FDreamSkillRoleDeclaration
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Name;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Source;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FName Socket;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillRoleKind Kind = EDreamSkillRoleKind::Object;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillRoleTiming Timing = EDreamSkillRoleTiming::Cast;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillRoleLoss Loss = EDreamSkillRoleLoss::Abort;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillRoleAccess Access = EDreamSkillRoleAccess::Read;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	EDreamSkillRoleScope Scope = EDreamSkillRoleScope::Authority;

	/** Zero permits an empty result. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 MinCount = 1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 MaxCount = 1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	bool bExplicit = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	FString SourceFile;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 SourceLine = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "DreamSkill")
	int32 SourceColumn = 0;

	bool Validate(FString& Error) const;
	FString Diagnostic(const FString& Reason) const;
};

/** IDs are stable within a role. Reuse of an ID for a different object requires a newer generation. */
struct DREAMSKILLCORE_API FDreamSkillRoleValue
{
	uint64 Id = 0;
	uint32 Generation = 1;
	TWeakObjectPtr<UObject> Object;
	FTransform World = FTransform::Identity;

	/** The provider calls this only on a newly created temporary. Borrowed objects have no cleanup. */
	bool Own(const FDreamSkillActionHandle& Handle, TFunction<void(UObject&)> Release);

private:
	friend class FDreamSkillRoleBindings;
	struct FOwnership;
	TSharedPtr<FOwnership> Ownership;
};

/** Installed by the authoritative host. Each query starts with an empty output, never a client list. */
using FDreamSkillRoleProvider = TFunction<bool(const FDreamSkillActionHandle&, const FDreamSkillRoleDeclaration&,
	TArray<FDreamSkillRoleValue>&, FString&)>;

/** One action generation. Resolve and release on the game thread. No replicated input can create a binding. */
class DREAMSKILLCORE_API FDreamSkillRoleBindings
{
public:
	FDreamSkillRoleBindings();
	~FDreamSkillRoleBindings();
	FDreamSkillRoleBindings(const FDreamSkillRoleBindings&) = delete;
	FDreamSkillRoleBindings& operator=(const FDreamSkillRoleBindings&) = delete;

	bool Begin(AActor* Authority, const FDreamSkillActionHandle& Handle, TConstArrayView<FDreamSkillRoleDeclaration> Declarations,
		FDreamSkillRoleProvider Provider, FString& Error);
	/** Cast and Release are captured once. Hit and Continuous run a fresh query on each call. */
	bool Resolve(const FDreamSkillActionHandle& Handle, EDreamSkillRoleTiming Timing, FString& Error);
	bool Refresh(const FDreamSkillActionHandle& Handle, FString& Error);
	bool Read(const FDreamSkillActionHandle& Handle, FName Name, TArray<FDreamSkillRoleValue>& Out) const;
	bool Contains(const FDreamSkillActionHandle& Handle, FName Name, uint64 Id, uint32 Generation) const;
	/** Drop a borrowed participant at a release marker. It cannot be captured again by this generation. */
	bool ReleaseBorrowed(const FDreamSkillActionHandle& Handle, FName Name);
	bool Transfer(const FDreamSkillActionHandle& Handle, FName Name, uint64 Id, uint32 Generation);
	bool End(const FDreamSkillActionHandle& Handle);

private:
	struct FState;
	TUniquePtr<FState> State;
	bool bBusy = false;
	bool Update(const FDreamSkillActionHandle& Handle, TOptional<EDreamSkillRoleTiming> Timing, FString& Error);
	void Clear();
};
