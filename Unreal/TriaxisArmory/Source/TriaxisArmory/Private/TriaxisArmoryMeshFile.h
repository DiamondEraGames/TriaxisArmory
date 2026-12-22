// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"

struct FMeshDescription;
struct FReferenceSkeleton;

/**
 * The .ckmesh file the Blender add-on reads (version 2 adds a skeleton and skin weights).
 *
 *   "CKBM" | uint32 version | uint32 header bytes | header (UTF-8 JSON) | blocks, in the header's "blocks" order
 *
 * Every block is a little-endian array (f32 or i32) of "count" scalars, in Blender's space: right-handed, Z up, metres.
 * A point (x, y, z) in Unreal cm is (x, -y, z) * 0.01 in Blender; a direction is (x, -y, z); a UV (u, v) is (u, 1 - v).
 * The Y flip maps Unreal's left-handed space onto Blender's right-handed one without mirroring the model, so faces keep
 * their corner order.
 *
 * Version 2: the header's "bones" lists the skeleton (name, parent index, bind pose as a row-major 4x4 in the mesh's
 * space, the bone's axes as Blender draws bones: Blender's bone Y is Unreal's bone X, bone Z is bone Z), and the blocks
 * skin_counts (influences per vertex), skin_bones and skin_weights carry the weights.
 */

struct FTriaxisMeshGroup
{
	/** Unreal's (imported) material slot name of the polygon group. */
	FName SlotName;
	/** The material asset of that slot (object path), empty when none. */
	FString MaterialPath;
	int32 SourceGroup = INDEX_NONE;
};

struct FTriaxisMeshBone
{
	FString Name;
	int32 Parent = INDEX_NONE;
	/** Row-major 4x4, Blender space, metres, Blender bone axes. */
	double Matrix[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
};

struct FTriaxisMeshData
{
	TArray<FVector3f> Positions;
	TArray<int32> FaceSizes;
	TArray<int32> CornerVerts;
	TArray<int32> FaceGroups;
	TArray<FVector3f> Normals;
	TArray<TArray<FVector2f>> UVs;
	TArray<FVector4f> Colors;
	TArray<FIntPoint> HardEdges;
	TArray<FTriaxisMeshGroup> Groups;
	TArray<FTriaxisMeshBone> Bones;
	/** Per vertex (Positions order): how many influences it has in SkinBones / SkinWeights. Empty: not skinned. */
	TArray<int32> SkinCounts;
	TArray<int32> SkinBones;
	TArray<float> SkinWeights;
	int32 DroppedFaces = 0;

	int32 NumCorners() const { return CornerVerts.Num(); }
	bool IsSkinned() const { return Bones.Num() > 0 && SkinCounts.Num() == Positions.Num(); }
	bool Validate(FString& OutError) const;
};

namespace TriaxisArmoryMesh
{
	constexpr double BlenderPerUnreal = 0.01;

	FVector3f ToBlenderPoint(const FVector3f& P);
	FVector3f ToBlenderVector(const FVector3f& V);
	FVector2f ToBlenderUV(const FVector2f& UV);

	/** An Unreal transform (cm) as Blender's object matrix (metres, row-major 4x4). */
	void TransformToBlenderMatrix(const FTransform& Transform, double OutRowMajor[16]);
	/** An Unreal bone's component-space transform as a Blender bone matrix (bone Y along Unreal's bone X). */
	void BoneTransformToBlenderMatrix(const FTransform& Transform, double OutRowMajor[16]);
	/** The way back: a Blender matrix (metres, row-major 4x4) as an Unreal transform (cm). */
	FTransform TransformFromBlenderMatrix(const double RowMajor[16]);
	/** The way back for bones (bone Y along Unreal's bone X). */
	FTransform BoneTransformFromBlenderMatrix(const double RowMajor[16]);

	/** Fills an empty mesh description with Data: geometry, material groups (named after Data.Groups) and skin weights. */
	void ToMeshDescription(const FTriaxisMeshData& Data, FMeshDescription& OutMeshDescription);

	bool Write(const FString& Path, const FTriaxisMeshData& Data, FString& OutError);
	bool Read(const FString& Path, FTriaxisMeshData& OutData, FString& OutError);

	/**
	 * Fills Data from a mesh description (static or skeletal): positions, polygons, normals, UVs, colors, hard edges and
	 * polygon group slot names. Only vertices faces use are written; OutVertexIndex[VertexID] is a vertex's index in Data
	 * (INDEX_NONE when unused).
	 */
	void FromMeshDescription(const FMeshDescription& MeshDescription, FTriaxisMeshData& OutData, TArray<int32>* OutVertexIndex = nullptr);
	/** Adds the skeleton (reference pose) and the skin weights of a skeletal mesh description to Data. */
	void AddSkin(const FMeshDescription& MeshDescription, const FReferenceSkeleton& Skeleton, const TArray<int32>& VertexIndex, FTriaxisMeshData& Data);
	/** Component-space reference pose of every bone. */
	TArray<FTransform> ComponentSpaceRefPose(const FReferenceSkeleton& Skeleton);
}
