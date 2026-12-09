#include "LevelAnchorOperations.h"
#include "LevelAnchorGizmo.h"
#include "LevelAnchorState.h"

#include "CanvasTypes.h"
#include "Components/MeshComponent.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "EditorModeManager.h"
#include "EdModeInteractiveToolsContext.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "LevelUtils.h"
#include "SceneView.h"
#include "ScopedTransaction.h"
#include "Selection.h"
#include "ToolContextInterfaces.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealEdGlobals.h"

#define LOCTEXT_NAMESPACE "LevelAnchor"

namespace
{
	TMap<TWeakObjectPtr<UWorld>, TStrongObjectPtr<ULevelAnchorState>> States;
	TWeakObjectPtr<UModeManagerInteractiveToolsContext> DrawContext;
	FDelegateHandle DrawHandle;
	FDelegateHandle EditorHook;
	FDelegateHandle CleanupHandle;
	FDelegateHandle PrePIEHandle;

	UWorld* EditWorld()
	{
		if (!GEditor || GEditor->PlayWorld)
		{
			return nullptr;
		}
		UWorld* World = GEditor->GetEditorWorldContext().World();
		return IsValid(World) && World->WorldType == EWorldType::Editor ? World : nullptr;
	}

	FVector GetPosition(UWorld* World)
	{
		const TStrongObjectPtr<ULevelAnchorState>* State = States.Find(World);
		return State ? State->Get()->Position : FVector::ZeroVector;
	}

	bool GetSelection(TArray<AActor*>& Actors, bool bMovable)
	{
		UWorld* World = EditWorld();
		if (!World || !GEditor->GetSelectedActors())
		{
			return false;
		}

		GEditor->GetSelectedActors()->GetSelectedObjects(Actors);
		for (AActor* Actor : Actors)
		{
			if (!IsValid(Actor) || Actor->GetWorld() != World || !Actor->GetRootComponent())
			{
				return false;
			}
			if (bMovable && (!Actor->IsEditable() || Actor->IsLockLocation() || FLevelUtils::IsLevelLocked(Actor)))
			{
				return false;
			}
		}
		return !Actors.IsEmpty();
	}

	FVector SelCenter(const TArray<AActor*>& Actors)
	{
		FBox Combined(ForceInit);
		for (AActor* Actor : Actors)
		{
			FBox MeshBounds(ForceInit);
			FBox OtherBounds(ForceInit);
			TInlineComponentArray<UPrimitiveComponent*> Components;
			Actor->GetComponents(Components, true);
			for (UPrimitiveComponent* Component : Components)
			{
				if (!Component->IsRegistered() || Component->IsVisualizationComponent() || Component->IsEditorOnly())
				{
					continue;
				}
				const FBox Bounds = Component->CalcBounds(Component->GetComponentTransform()).GetBox();
				if (!Bounds.IsValid || Bounds.Min.ContainsNaN() || Bounds.Max.ContainsNaN()
					|| Bounds.GetExtent().IsNearlyZero())
				{
					continue;
				}
				if (Component->IsA<UMeshComponent>())
				{
					MeshBounds += Bounds;
				}
				else
				{
					OtherBounds += Bounds;
				}
			}
			if (MeshBounds.IsValid || OtherBounds.IsValid)
			{
				Combined += MeshBounds.IsValid ? MeshBounds : OtherBounds;
			}
			else
			{
				Combined += Actor->GetActorLocation();
			}
		}
		return Combined.GetCenter();
	}

	bool ParentMoves(AActor* Actor, const TSet<AActor*>& Selected)
	{
		for (USceneComponent* Child = Actor->GetRootComponent(); Child && !Child->IsUsingAbsoluteLocation();)
		{
			Child = Child->GetAttachParent();
			if (Child && Selected.Contains(Child->GetOwner()) && Child == Child->GetOwner()->GetRootComponent())
			{
				return true;
			}
		}
		return false;
	}

	void DrawAnchor(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
	{
		UWorld* World = EditWorld();
		const FSceneView* View = RenderAPI->GetSceneView();
		if (!Canvas || Canvas->IsHitTesting() || !World || !View || !View->Family || View->Family->Scene != World->Scene)
		{
			return;
		}
		const bool bLevelViewport = GEditor->GetLevelViewportClients().ContainsByPredicate(
			[View](const FLevelEditorViewportClient* Client)
			{
				return Client && !Client->IsInGameView() && Client->Viewport == View->Family->RenderTarget;
			});
		if (!bLevelViewport)
		{
			return;
		}

		LevelAnchor::DrawGizmo(*Canvas, *View, LevelAnchor::PreviewPos(World, GetPosition(World)), View->Family->DebugDPIScale);
	}

	void BindViewportHUD()
	{
		if (!DrawContext.IsValid())
		{
			UModeManagerInteractiveToolsContext* Context = GLevelEditorModeTools().GetInteractiveToolsContext();
			DrawHandle = Context->OnDrawHUD.AddStatic(&DrawAnchor);
			DrawContext = Context;
		}
	}
}

void ULevelAnchorState::PostEditUndo()
{
	Super::PostEditUndo();
	if (GEditor)
	{
		GEditor->RedrawLevelEditingViewports(LevelAnchor::IsPicked());
	}
}

namespace LevelAnchor
{
	void Startup()
	{
		RegisterGizmoMode();
		FLevelEditorModule& EditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
		EditorHook = EditorModule.OnLevelEditorCreated().AddLambda([](TSharedPtr<ILevelEditor>)
		{
			BindViewportHUD();
		});
		if (EditorModule.GetLevelEditorInstance().IsValid())
		{
			BindViewportHUD();
		}
		CleanupHandle = FWorldDelegates::OnWorldCleanup.AddLambda([](UWorld* World, bool, bool)
		{
			DropWorld(World);
			States.Remove(World);
		});
		PrePIEHandle = FEditorDelegates::PreBeginPIE.AddLambda([](bool) { DeselectAnchor(); });
	}

	void Shutdown()
	{
		if (FLevelEditorModule* EditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor"))
		{
			EditorModule->OnLevelEditorCreated().Remove(EditorHook);
		}
		if (DrawContext.IsValid())
		{
			DrawContext->OnDrawHUD.Remove(DrawHandle);
			DrawContext.Reset();
		}
		FWorldDelegates::OnWorldCleanup.Remove(CleanupHandle);
		FEditorDelegates::PreBeginPIE.Remove(PrePIEHandle);
		UnregisterGizmoMode();
		States.Empty();
	}

	bool CanEdit()
	{
		return EditWorld() != nullptr;
	}

	bool CanMoveSelection()
	{
		TArray<AActor*> Actors;
		return GetSelection(Actors, true);
	}

	bool CanCaptureSelection()
	{
		TArray<AActor*> Actors;
		return GetSelection(Actors, false);
	}

	FVector GetAnchor()
	{
		UWorld* World = EditWorld();
		return PreviewPos(World, GetPosition(World));
	}

	void SetAnchor(const FVector& Position)
	{
		EndGrab(true);
		UWorld* World = EditWorld();
		if (!World || Position.ContainsNaN() || Position == GetPosition(World))
		{
			return;
		}
		TStrongObjectPtr<ULevelAnchorState>& State = States.FindOrAdd(World);
		if (!State.IsValid())
		{
			State.Reset(NewObject<ULevelAnchorState>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional));
		}
		const FScopedTransaction Transaction(LOCTEXT("SetAnchor", "Set Level Anchor"));
		State->Modify(false);
		State->Position = Position;
		GEditor->RedrawLevelEditingViewports(IsPicked());
	}

	void ResetAnchor()
	{
		SetAnchor(FVector::ZeroVector);
	}

	void MoveAnchorToModelCenter()
	{
		TArray<AActor*> Actors;
		if (GetSelection(Actors, false))
		{
			SetAnchor(SelCenter(Actors));
		}
	}

	void MoveModelsToAnchor()
	{
		TArray<AActor*> Actors;
		if (!GetSelection(Actors, true))
		{
			return;
		}
		const FVector Delta = GetAnchor() - SelCenter(Actors);
		if (Delta.IsNearlyZero() || Delta.ContainsNaN())
		{
			return;
		}
		const TSet<AActor*> Selected(Actors);
		TArray<AActor*> Roots;
		for (AActor* Actor : Actors)
		{
			if (!ParentMoves(Actor, Selected))
			{
				Roots.Add(Actor);
			}
		}
		const FScopedTransaction Transaction(LOCTEXT("MoveModels", "Move Models to Level Anchor"));
		for (AActor* Actor : Roots)
		{
			Actor->Modify();
			Actor->GetRootComponent()->Modify();
			GEditor->ApplyDeltaToActor(Actor, true, &Delta, nullptr, nullptr);
			Actor->PostEditMove(true);
		}
		if (GUnrealEd)
		{
			GUnrealEd->UpdatePivotLocationForSelection();
		}
		GEditor->RedrawLevelEditingViewports();
	}
}

#undef LOCTEXT_NAMESPACE
