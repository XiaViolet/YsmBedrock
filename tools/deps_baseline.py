"""Remaining cyclic includes after phase 3 of the Java UI parity refactor."""

CYCLIC_EDGES = {
    "DeferredModelAudio": ['ModelAudio'],
    "ModelAudio": ['DeferredModelAudio'],
    "HandAnimationController": ['TaczCompat'],
    "TaczCompat": ['HandAnimationController'],
    "Molang": ['molang/MolangInternal'],
    "molang/MolangInternal": ['Molang'],
}
