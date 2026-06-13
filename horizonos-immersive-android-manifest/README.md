# Archived: Horizon OS immersive Android manifest

Archived from `v-sekai-multiplayer-fabric/godot`, branch `feat/horizonos-immersive`
(commit `985cd48d5cf4121d775dad29c4fc7573bdc804bd`). The branch was deleted after
archiving; this folder preserves the before/after of the only changed file.

## Files
- `AndroidManifest.before.xml` — stock template (`origin/master`).
- `AndroidManifest.after.xml` — modified for Horizon OS immersive VR.
- `COMMIT.txt` — original commit metadata and message.

Source path in the engine tree:
`platform/android/java/app/src/main/AndroidManifest.xml`

## What changed
Two additions to make a Quest 3 export take immersive focus instead of rendering
as a flat 2D panel:

1. `<uses-feature android:name="android.hardware.vr.headtracking" android:required="true" android:version="1" />`
2. `<category android:name="com.oculus.intent.category.VR" />` on the launcher
   activity-alias intent-filter.

## Why it was archived rather than merged
Both additions are unconditional in the stock app template, which is used by
**every** Godot Android export. With `android:required="true"`, the headtracking
feature would mark all Godot Android apps as VR-only (uninstallable on phones),
and the Oculus VR launcher category would be baked into every export. An
upstream-ready version would gate both behind the OpenXR/XR export setting
(Godot's `xr_features` manifest injection) rather than editing the template
directly. Preserved here for reference.
