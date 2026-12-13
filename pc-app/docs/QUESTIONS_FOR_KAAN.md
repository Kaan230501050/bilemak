# CNC Grinder v2 — Questions to confirm with Kaan

The 22 Nov machine-data document is the source of the current configuration. The following details are not specified there and are intentionally not guessed in the software.

1. **Wheel Y datum:** What is the measured machine-coordinate Y center of the common wheel spindle? Is it identical for all three wheels?
2. **Wheel Z datum:** Confirm that all wheel centers are at Z=0, as inferred from the statement that Z=0 puts the wheel center and tool axis at the same height.
3. **X travel datum:** The document gives 300 mm of X travel and +X=right, but not the exact usable minimum/maximum relative to machine zero. Is 0…300 mm correct?
4. **Y travel datum:** The document gives about 250 mm and +Y toward the wheels. Confirm the exact usable range and the Y coordinate of the rear-most position.
5. **Y-zero vs machine-zero definition:** The document defines machine zero at the holder front-face center, while also saying Y=0 is the rearmost tool-head position. Confirm the coordinate transform between these two references and which one is used for wheel-center Y measurements.
6. **C axis:** What are its positive direction, mechanical travel limits, and intended zero/reference procedure?
7. **Flat-face contact geometry:** Confirm which part of the flat wheel periphery contacts the end face and whether initial contact should be at the wheel's near-Y tangent.
8. **Flat-face sweep:** Confirm the intended sweep strategy across the circular end face, including which axes move, whether A rotates, and whether C remains at zero.
9. **Process values:** What are the depth of cut, approach/retract distance, feed rate, raster overlap/stepover, and required finish allowance for step 1?
10. **Holder clearance:** What minimum safe clearance is required? The preview reports a simplified static axial gap equal to tool stickout, but it cannot classify that as safe until the required clearance is specified; full swept-volume collision detection is not implemented.
11. **Tool setup:** Confirm the initial test tool's actual diameter, measured stickout, and whether the 10 mm minimum stickout is final.
12. **Wheel stations:** Confirm the three X center positions (60, 172, 224 mm), wheel thickness, and whether wheel center positions are measured from machine zero.
13. **End-face detail:** For step 1 only, should the flat cut simply remove tip damage to a measured length, or is there a specified target end-face plane/amount to remove?
14. **45° wheel edge profile:** What is the bevel width and exact profile for the finish and rough wheels? The current 3D view labels the 45° edges but shows their Ø150 × 12 mm cylindrical envelopes only.

## Important scope boundary

This milestone creates a 3D relative layout, a sampled end-face coverage visualization, basic X/Y/Z travel checks where data exists, and a simplified holder-to-wheel static clearance estimate. It is not a validated machining trajectory. Do not send these points to the STM32 or use them to run the grinder.

## Current preview mapping — please confirm or correct

The provisional raster maps each sampled end-face point `(face_x, face_z)` to:

- `X_tool_head = flat_wheel_center_X - face_x`
- `Y_tool_head = wheel_center_Y - wheel_radius - tool_stickout`
- `Z_wheel_head = face_z`
- `A = 0°`, `C = 0°`

The 3D layout uses a holder-face-local Y coordinate so it can show the relative contact arrangement without inventing the absolute wheel-center Y. Please confirm the signs, which component should move for the flat-face sweep, and whether the wheel's near-Y tangent is the correct contact surface for step 1.
