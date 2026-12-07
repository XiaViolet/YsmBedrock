"""Cyclic module includes recorded from the unmodified 5adaa22 source tree."""

CYCLIC_EDGES = {
    "DefaultAnimations": ['ModelPack'],
    "ModelPack": ['DefaultAnimations', 'mod/ModelWarnings'],
    "mod/ModelWarnings": ['ModelPack'],
    "DeferredModelAudio": ['ModelAudio'],
    "ModelAudio": ['DeferredModelAudio'],
    "HandAnimationController": ['TaczCompat'],
    "TaczCompat": ['HandAnimationController'],
    "ModelPreview": ['YsmUi', 'ui/UiPreviewFrame'],
    "PreviewDepthRenderer": ['ModelPreview'],
    "WheelGeometry": ['ui/UiScene'],
    "YsmUi": ['ModelPreview', 'WheelGeometry', 'ui/UiCatalogWorker', 'ui/UiRouter', 'ui/UiRuntime', 'ui/UiScene', 'ui/UiWheel'],
    "ui/UiCatalogWorker": ['ModelPreview', 'PreviewDepthRenderer'],
    "ui/UiPreviewFrame": ['ModelPreview', 'ui/UiScene'],
    "ui/UiRouter": ['ui/UiScene'],
    "ui/UiRuntime": ['YsmUi'],
    "ui/UiScene": ['ModelPreview'],
    "ui/UiWheel": ['ui/UiScene'],
    "Molang": ['molang/MolangInternal'],
    "molang/MolangInternal": ['Molang'],
}
