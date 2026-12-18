# Camera rigs

Open **窗口 → 摄影机轨迹示例** or [CameraRig.dsks](CameraRig.dsks). Use **角色预览** and **镜头** together. The sample uses the Minimal backend. It requires no external stage file or world plugin. Install the UE mannequin templates or bind a project mesh and animation for the viewport.

| Action | Exercise |
|---|---|
| [Orbit.Cast](Orbit.dsk) | Move around Hero through 150 degrees with a changing rail, LookAt, bank, focus, aperture and camera shake. Use **烘焙** to flatten the shot for Sequencer. |
| [Dolly.Cast](Dolly.dsk) | Edit a manual, anchor-local camera shot in Sequencer and import the changes into a draft. |

## Edit a shot

1. Choose a diamond on the 3D guide or timeline. The free viewport stays independent of the live final image. **跟随镜头** toggles the main viewport to the final lens. The inset closes when the viewer policy ends.
2. Drag a guide key to move it in the view plane. The editor converts the new point back through the orbit and anchor transform. The guide omits shake. The final camera includes it.
3. Choose a curve. Drag horizontally to change time and vertically to edit the value. Shift restricts the drag to time, Ctrl to value and Esc cancels. The first key stays at zero. Add at an unused playhead time or remove a noninitial key while retaining at least two keys.
4. In the **镜头** tab, scroll to numeric properties and select **应用** to update the draft or **重载** to discard pending fields. Each accepted gesture is a single undo step. Use **保存** explicitly. Shared or inherited sources require editing at their original declaration.

## Playback rules

Declare CameraRig inside an action with View. Use one camera source per action. The rig cannot be combined with a separate Stage or inline camera track. Name an Anchor. Give each key a stable ID and an increasing time in milliseconds or an action marker. The last key must be at or before View.Recover.

Positions and Pivot use the anchor's local frame in centimetres, ignoring actor scale. Orbit rotates the offset around the pivot and the anchor's up axis. LookAt uses the target's transform and the same pivot offset. With LookAt, Rotation adds an aim offset. Otherwise Rotation gives the manual anchor-local pitch, yaw and roll. Hand-authored Euler turns can exceed 180 degrees. The project must supply all named actors. A lost target releases the local shot.

The left key controls its outgoing interval. Linear interpolates each channel. Step holds until the next key. Smooth uses smoothstep. Rail uses time-weighted cubic Hermite tangents for position and smoothstep for the remaining channels. FOV is horizontal degrees, Focus is distance in cm, Aperture is the f-number, Orbit is degrees and Shake is displacement in cm. Frequency is in Hz. Shake integrates the frequency curve from time zero, so scrub order does not matter.

## Exchange with Sequencer

**导出** creates a new Level Sequence in `/Game/DreamSkill/Cameras` and opens Sequencer. The reversible subset is one local CineCamera, one full-length Camera Cut, six transform channels and three lens channels. Keep the original bindings, source ID markers, section ranges, millisecond timebase, key count and order. Use Linear or Step. To retime, keep all nine channel times and outgoing interpolation aligned. Existing ID markers may stay at their original times or follow their keys. Added tracks, stale drafts and incompatible edits are rejected.

Select the corresponding sequence in the asset picker and use **导回** on its original action. It reads the edited native channels and applies one undoable draft change. Save the draft and export a new sequence before a new editing round. The fingerprint covers the compiled set.

**烘焙** samples the current fixed world transforms every millisecond through Recover, up to 120 seconds. The result captures LookAt, curved rails, orbits and shake at those transforms. It cannot recover the original controls and is rejected on import. Dynamic gameplay targets, viewer policies and action outcomes are outside the exported camera tracks.
