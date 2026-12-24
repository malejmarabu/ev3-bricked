package dev.bricked.hardware.sensor;

import dev.bricked.hardware.port.Port;
import dev.bricked.hardware.port.UARTPort;
import dev.bricked.robotics.SampleProvider;

/**
 * <b>Lego EV3 Ultrasonic sensor</b><br>
 * The EV3 Ultrasonic sensor measures distance to an object in front of the
 * sensor. It can also be used to detect other (active) Ultrasonic sensors in
 * the vicinity.
 * 
 * 
 * 
 * <p>
 * <table border=1>
 * <tr>
 * <th colspan=4>Supported modes</th>
 * </tr>
 * <tr>
 * <th>Mode name</th>
 * <th>Description</th>
 * <th>unit(s)</th>
 * <th>Getter</th>
 * </tr>
 * <tr>
 * <td>Distance</td>
 * <td>Measures distance to an object in front of the sensor</td>
 * <td>Meter</td>
 * <td> {@link #getDistanceMode() }</td>
 * </tr>
 * <tr>
 * <td>Listen</td>
 * <td>Listens for other ultrasonic sensors</td>
 * <td>Boolean</td>
 * <td> {@link #getListenMode() }</td>
 * </tr>
 * </table>
 * 
 * 
 * <p>
 * <b>Sensor configuration</b><br>
 * The sensor can be switched off and on using the {@link #enable} and
 * {@link #disable} methods. Disabling the sensor also shuts down the lights.
 * 
 * <p>
 * 
 * See <a href="http://www.ev-3.net/en/archives/844"> Sensor Product page </a>
 * See <a href="http://sourceforge.net/p/lejos/wiki/Sensor%20Framework/"> The
 *      leJOS sensor framework</a>
 * See {@link dev.bricked.robotics.SampleProvider leJOS conventions for
 *      SampleProviders}
 * 
 *      <p>
 * 
 * 
 * @author Aswin Bouwmeester
 * 
 */
public class EV3UltrasonicSensor extends UARTSensor {

  private static final int DISABLED    = 3;
  private static final int SWITCHDELAY = 200;

  protected void init() {
    setModes(new SensorMode[] { new DistanceMode(), new ListenMode() });
  }

  /**
   * Create the Ultrasonic sensor class.
   * 
   * @param port
   */
  public EV3UltrasonicSensor(Port port) {
    super(port, 0);
    init();
  }

  /**
   * Create the Ultrasonic sensor class.
   * 
   * @param port
   */
  public EV3UltrasonicSensor(UARTPort port) {
    super(port, 0);
    init();
  }

  /**
   * <b>Lego EV3 Ultrasonic sensor, Listen mode</b><br>
   * Listens for the presence of other ultrasonic sensors. 
   * 
   * <p>
   * <b>Size and content of the sample</b><br>
   * The sample contains one elements indicating the presence of another ultrasonic sensor. 
   * A value of 1 indicates that the sensor detects another ultrasonic sensor.
   * 
   * @return A sampleProvider
   */  
  public SampleProvider getListenMode() {
    return getMode(1);
  }

  /**
   * <b>Lego EV3 Ultrasonic sensor, Distance mode</b><br>
   * Measures distance to an object in front of the sensor
   * 
   * <p>
   * <b>Size and content of the sample</b><br>
   * The sample contains one elements representing the distance (in metres) to an object in front of the sensor.
   * unit).
   * 
   * @return A sampleProvider
   */
  public SampleProvider getDistanceMode() {
    return getMode(0);
  }

  /**
   * Measures distance to obstacle in centimeters.
   * 
   * @return distance in cm, or Float.POSITIVE_INFINITY if no obstacle detected.
   */
  public float getDistanceCm() {
    switchMode(0, SWITCHDELAY);
    int raw = port.getShort();
    if (raw == 2550) return Float.POSITIVE_INFINITY;
    return (float) raw * 0.1f; // raw is in mm, so * 0.1 = cm
  }

  /**
   * Measures distance to obstacle in meters.
   * 
   * @return distance in meters, or Float.POSITIVE_INFINITY.
   */
  public float getDistanceMeters() {
    switchMode(0, SWITCHDELAY);
    int raw = port.getShort();
    if (raw == 2550) return Float.POSITIVE_INFINITY;
    return (float) raw * 0.001f;
  }

  /**
   * Determines whether an obstacle is present within measurable range.
   */
  public boolean isObjectDetected() {
    return !Float.isInfinite(getDistanceCm());
  }

  /**
   * Enable the sensor. This puts the indicater LED on.
   */
  public void enable() {
    switchMode(0, SWITCHDELAY);
  }

  /**
   * Disable the sensor. This puts the indicater LED off.
   */
  public void disable() {
    switchMode(DISABLED, SWITCHDELAY);
  }

  /**
   * Indicate that the sensor is enabled.
   * 
   * @return True, when the sensor is enabled. <br>
   *         False, when the sensor is disabled.
   */
  public boolean isEnabled() {
    return (currentMode == DISABLED) ? false : true;
  }


private class DistanceMode implements SampleProvider, SensorMode {
    private static final int   MODE = 0;
    private static final float toSI = 0.001f;

    @Override
    public int sampleSize() {
      return 1;
    }

    @Override
    public void fetchSample(float[] sample, int offset) {
        sample[offset] = getDistanceMeters();
    }

    @Override
    public String getName() {
      return "Distance";
    }

  }

  /**
   * Represents a Ultrasonic sensor in listen mode
   */
  private class ListenMode implements SampleProvider, SensorMode {
    private static final int MODE = 2;

    @Override
    public int sampleSize() {
      return 1;
    }

    @Override
    public void fetchSample(float[] sample, int offset) {
        sample[offset] = isUltrasoundHeard() ? 1 : 0;
    }

    @Override
    public String getName() {
      return "Listen";
    }
  }

    /**
     * Is another ultrasonic sensor working nearby? This sensor then only listens.
     * @return true if it is
     */
    public boolean isUltrasoundHeard()
    {
        switchMode(2, SWITCHDELAY);
        return (port.getShort() & 0xff) != 0;
    }
}
