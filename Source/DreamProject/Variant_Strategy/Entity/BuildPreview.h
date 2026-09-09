// BuildPreview.h - 建造预览（Ghost）Actor：无碰撞、默认空 mesh。
// 用法：spawn 它，给 PreviewMesh 设上要建建筑的网格（半透明），随光标移动；确认时销毁并 spawn 真建筑。

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BuildPreview.generated.h"

UCLASS(Blueprintable)
class ABuildPreview : public AActor
{
	GENERATED_BODY()

public:
	ABuildPreview();

	// 根节点（无碰撞）
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	USceneComponent* RootComp;

	// 占位用的空 mesh 组件：默认无网格、关闭碰撞；蓝图/代码里给 Mesh 赋值即可当 Ghost。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Preview")
	UStaticMeshComponent* PreviewMesh;
};
