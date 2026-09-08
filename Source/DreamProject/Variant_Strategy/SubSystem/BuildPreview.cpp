// BuildPreview.cpp - 建造预览 Actor 实现

#include "SubSystem/BuildPreview.h"
#include "Components/StaticMeshComponent.h"

ABuildPreview::ABuildPreview()
{
	// 不随关卡存读（预览是运行期临时物）
	bIsEditorOnlyActor = false;

	RootComp = CreateDefaultSubobject<USceneComponent>(TEXT("RootComp"));
	RootComponent = RootComp;

	PreviewMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PreviewMesh"));
	PreviewMesh->SetupAttachment(RootComp);

	// 空 mesh + 关碰撞：纯预览占位
	PreviewMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PreviewMesh->SetVisibility(true);
}
