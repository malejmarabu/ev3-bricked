/**
 * The EV3 brick: motors, sensors, display, sound and network. The classes are the same as
 * in Python and C++, only the names are written the Java way (run_angle = runAngle,
 * distance = getDistance(), wait = await).
 *
 * <p>Angles are in degrees, speeds in degrees per second, distances in millimetres and
 * times in milliseconds. {@link dev.bricked.hardware.DeviceException} says what is wrong,
 * e.g. that a motor is not connected.
 *
 * <p>The packages below (robotics, hardware) have more: navigation, filters and sensors of
 * other makers.
 */
package dev.bricked;
