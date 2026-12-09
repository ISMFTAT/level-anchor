#include "LevelAnchorPicking.h"
#include "LevelAnchorOperations.h"

#include "CollisionQueryParams.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Editor.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "LevelEditorViewport.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "StaticMeshResources.h"
#include "UnrealClient.h"

namespace
{
	struct FPickRay
	{
		FVector Origin;
		FVector Direction;

		bool ClipToBounds(const FBox& Box, FVector& Start, FVector& End) const
		{
			if (!Box.IsValid)
			{
				return false;
			}
			const double Center = FVector::DotProduct(Box.GetCenter() - Origin, Direction);
			const double Radius = FVector::DotProduct(Box.GetExtent(), Direction.GetAbs()) + 1.0;
			if (Center + Radius <= 0.0)
			{
				return false;
			}
			Start = Origin + Direction * FMath::Max(0.0, Center - Radius);
			End = Origin + Direction * (Center + Radius);
			return FMath::LineBoxIntersection(Box.ExpandBy(0.01), Start, End, End - Start);
		}
	};

	bool TraceStaticMesh(const UStaticMeshComponent& Component, int32 InstanceIndex, int32 HitSection,
		const FSceneView& View, const FPickRay& Ray, FVector& Position)
	{
		const UStaticMesh* Mesh = Component.GetStaticMesh();
		const FStaticMeshRenderData* Data = Mesh && !Mesh->IsCompiling() ? Mesh->GetRenderData() : nullptr;
		if (!Data || Data->LODResources.IsEmpty())
		{
			return false;
		}
		const int32 MinLOD = Component.bOverrideMinLOD ? Component.MinLOD : Mesh->GetMinLODIdx();
		const int32 RequestedLOD = Component.ForcedLodModel > 0 ? Component.ForcedLodModel - 1 :
			ComputeStaticMeshLOD(Data, FVector4(Component.Bounds.Origin, 1), Component.Bounds.SphereRadius, View, MinLOD);
		const FStaticMeshLODResources* LOD = Data->GetCurrentFirstLOD(FMath::Clamp(RequestedLOD, 0, Data->LODResources.Num() - 1));
		if (!LOD || LOD->VertexBuffers.PositionVertexBuffer.GetAllocatedSize() == 0)
		{
			return false;
		}
		const FIndexArrayView Indices = LOD->IndexBuffer.GetArrayView();
		if (Indices.Num() < 3)
		{
			return false;
		}
		const USplineMeshComponent* Spline = Cast<USplineMeshComponent>(&Component);
		const auto GetVertex = [LOD, Spline](uint32 Index) -> FVector
		{
			FVector Vertex(LOD->VertexBuffers.PositionVertexBuffer.VertexPosition(Index));
			if (Spline)
			{
				const int32 Axis = Spline->GetForwardAxis();
				const FTransform Slice = Spline->CalcSliceTransform(Vertex[Axis]);
				Vertex[Axis] = 0;
				Vertex = Slice.TransformPosition(Vertex);
			}
			return Vertex;
		};
		const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&Component);
		const int32 FirstInstance = InstanceIndex == INDEX_NONE ? 0 : InstanceIndex;
		const int32 EndInstance = InstanceIndex != INDEX_NONE ? InstanceIndex + 1 : (Instances ? Instances->GetInstanceCount() : 1);
		double Nearest = TNumericLimits<double>::Max();
		for (int32 Instance = FirstInstance; Instance < EndInstance; ++Instance)
		{
			FTransform Transform = Component.GetComponentTransform();
			if (Instances && !Instances->GetInstanceTransform(Instance, Transform, true))
			{
				continue;
			}
			const FBox Bounds = Spline ? Component.Bounds.GetBox() : Mesh->GetBoundingBox().TransformBy(Transform);
			FVector Start, End;
			if (!Ray.ClipToBounds(Bounds, Start, End))
			{
				continue;
			}
			const FVector LocalStart = Transform.InverseTransformPosition(Start);
			const FVector LocalEnd = Transform.InverseTransformPosition(End);
			for (int32 SectionIndex = 0; SectionIndex < LOD->Sections.Num(); ++SectionIndex)
			{
				if (LOD->Sections.IsValidIndex(HitSection) && SectionIndex != HitSection)
				{
					continue;
				}
				const FStaticMeshSection& Section = LOD->Sections[SectionIndex];
				const uint32 EndIndex = Section.FirstIndex + Section.NumTriangles * 3;
				if (EndIndex > static_cast<uint32>(Indices.Num()))
				{
					continue;
				}
				for (uint32 I = Section.FirstIndex; I < EndIndex; I += 3)
				{
					FVector Point, Normal;
					if (FMath::SegmentTriangleIntersection(LocalStart, LocalEnd, GetVertex(Indices[I]),
						GetVertex(Indices[I + 1]), GetVertex(Indices[I + 2]), Point, Normal))
					{
						const FVector WorldPoint = Transform.TransformPosition(Point);
						const double Distance = FVector::DotProduct(WorldPoint - Ray.Origin, Ray.Direction);
						if (Distance < Nearest)
						{
							Nearest = Distance;
							Position = WorldPoint;
						}
					}
				}
			}
		}
		return Nearest < TNumericLimits<double>::Max();
	}

	bool SurfaceHit(HHitProxy* Proxy, const FSceneView& View, const FPickRay& Ray, FVector& Position)
	{
		UPrimitiveComponent* Component = nullptr;
		AActor* Actor = nullptr;
		int32 Instance = INDEX_NONE, Section = INDEX_NONE;
		if (const HInstancedStaticMeshInstance* InstanceHit = HitProxyCast<HInstancedStaticMeshInstance>(Proxy))
		{
			Component = InstanceHit->Component.Get();
			Instance = InstanceHit->InstanceIndex;
		}
		else if (const HActor* ActorHit = HitProxyCast<HActor>(Proxy))
		{
			Actor = ActorHit->Actor.Get();
			Component = const_cast<UPrimitiveComponent*>(ActorHit->PrimComponent.Get());
			Section = ActorHit->SectionIndex;
		}
		if (const UStaticMeshComponent* StaticMesh = Cast<UStaticMeshComponent>(Component))
		{
			if (TraceStaticMesh(*StaticMesh, Instance, Section, View, Ray, Position))
			{
				return true;
			}
		}
		if (!Component && !Actor)
		{
			return false;
		}
		FVector Start, End;
		if (!Ray.ClipToBounds(Component ? Component->Bounds.GetBox() : Actor->GetComponentsBoundingBox(true), Start, End))
		{
			return false;
		}
		FHitResult Hit;
		const FCollisionQueryParams Params(SCENE_QUERY_STAT(LevelAnchorPick), true);
		if ((Component && Component->LineTraceComponent(Hit, Start, End, Params)) ||
			(Actor && Actor->ActorLineTraceSingle(Hit, Start, End, ECC_Visibility, Params)))
		{
			Position = Hit.ImpactPoint;
			return true;
		}
		return false;
	}
}

bool LevelAnchor::PickAt(FLevelEditorViewportClient& Client, FIntPoint Pixel)
{
	if (!CanEdit() || !Client.Viewport || Client.GetWorld() != GEditor->GetEditorWorldContext().World())
	{
		return false;
	}
	FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Client.Viewport, Client.GetScene(), Client.EngineShowFlags));
	const FSceneView* View = Client.CalcSceneView(&Family);
	if (!View || !View->UnscaledViewRect.Contains(Pixel))
	{
		return false;
	}
	FPickRay Ray;
	FSceneView::DeprojectScreenToWorld(FVector2D(Pixel), View->UnscaledViewRect,
		View->ViewMatrices.GetInvViewMatrix(), View->ViewMatrices.GetInvProjectionMatrix(), Ray.Origin, Ray.Direction);
	TArray<HHitProxy*> Hits;
	Client.Viewport->GetHitProxyMap(FIntRect(Pixel, Pixel + FIntPoint(1, 1)), Hits);
	FVector Position;
	if (Hits.IsEmpty() || !SurfaceHit(Hits[0], *View, Ray, Position))
	{
		const FVector Normal = View->GetViewDirection();
		const double Dot = FVector::DotProduct(Ray.Direction, Normal);
		if (FMath::IsNearlyZero(Dot))
		{
			return false;
		}
		double Depth = FVector::DotProduct(GetAnchor() - Ray.Origin, Normal);
		if (Client.IsPerspective() && Depth <= 0.0)
		{
			const double FocusDepth = FVector::DotProduct(Client.GetLookAtLocation() - Ray.Origin, Normal);
			Depth = FocusDepth > 0.0 ? FocusDepth : 1000.0;
		}
		Position = Ray.Origin + Ray.Direction * (Depth / Dot);
	}
	if (Position.ContainsNaN())
	{
		return false;
	}
	SetAnchor(Position);
	return true;
}
