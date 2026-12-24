"""
The EV3 brick in Python. The same program runs in python3 and in micropython.

    from ev3core import *

    motor = Motor(Port.A)
    motor.run_angle(360)                # one turn, 360 degrees
    if TouchSensor(Port.S1).is_pressed:
        Sound.beep()

Angles are in degrees, speeds in degrees per second, distances in millimetres and
times in milliseconds. A timeout of 0 means no limit. If something is wrong, OSError
says what, e.g. "motor B is not connected".
"""
import _ev3
from collections import namedtuple

__all__ = ["Port", "Stop", "Color", "LedColor", "Button", "Motor", "DriveBase", "wait_all_stopped",
           "Sensor", "TouchSensor", "ColorSensor", "UltrasonicSensor", "GyroSensor",
           "InfraredSensor", "LightSensor", "SoundSensor", "find_sensor",
           "Buttons", "Leds", "Sound", "Display", "Battery", "Network", "Wifi", "Bluetooth", "Usb",
           "Connection", "WifiNetwork", "BluetoothDevice", "PairingRequest"]


class Port:
    """Sockets of the brick: S1 to S4 for sensors, A to D for motors."""
    S1, S2, S3, S4, A, B, C, D = range(8)


class Stop:
    """What a motor does when it has arrived: COAST turns freely, BRAKE brakes, HOLD keeps
    the position actively."""
    COAST, BRAKE, HOLD = range(3)


class Color:
    """Colors of the color sensor."""
    NONE, BLACK, BLUE, GREEN, YELLOW, RED, WHITE, BROWN = range(8)


class LedColor:
    """Colors of the lights under the buttons."""
    OFF, GREEN, RED, ORANGE = range(4)


class Button:
    """Buttons of the brick."""
    UP, DOWN, LEFT, RIGHT, ENTER, BACK = range(6)


def _background(listen):
    """Calls listen() again and again in a thread. An error in a callback of the program is
    printed and does not end the thread."""
    def work():
        while True:
            try:
                listen()
            except Exception as e:
                _print_error(e)
    try:
        from threading import Thread
        Thread(target=work, daemon=True).start()
    except ImportError:
        from _thread import start_new_thread
        start_new_thread(work, ())


def _print_error(e):
    import sys
    if hasattr(sys, "print_exception"):  # MicroPython
        sys.print_exception(e)
    else:
        import traceback
        traceback.print_exception(type(e), e, e.__traceback__)


# ---------------------------------------------------------------- motors

class Motor:
    """Motor of the EV3 or NXT. The moves wait for the end unless wait is False."""

    def __init__(self, port, reverse=False):
        """With reverse the motor turns the other way."""
        self.port = port
        _ev3.motor_set_reverse(port, reverse)  # also reports a missing motor

    @property
    def is_connected(self):
        """False when the motor was unplugged."""
        return _ev3.motor_connected(self.port)

    @property
    def name(self):
        """Name of the driver, e.g. "lego-ev3-l-motor"."""
        return _ev3.motor_get_name(self.port)

    @property
    def position(self):
        """Angle since the start or since reset_position()."""
        return _ev3.motor_get_position(self.port)

    @property
    def speed(self):
        """Present speed."""
        return _ev3.motor_get_speed(self.port)

    @property
    def max_speed(self):
        """The fastest speed of this motor. Higher ones are limited to it."""
        return _ev3.motor_get_max_speed(self.port)

    @property
    def is_running(self):
        """A movement has not ended yet."""
        return _ev3.motor_is_running(self.port)

    @property
    def is_stalled(self):
        """Something blocks the motor."""
        return _ev3.motor_is_stalled(self.port)

    @property
    def is_holding(self):
        """The motor keeps its position, see Stop.HOLD."""
        return _ev3.motor_is_holding(self.port)

    def run(self, speed=360):
        """Turn until stop() is called."""
        _ev3.motor_run(self.port, speed)

    def run_direct(self, power):
        """Set the power from -100 to 100 % without a regulation of the speed."""
        _ev3.motor_run_direct(self.port, power)

    def run_angle(self, angle, speed=360, stop=Stop.HOLD, wait=True):
        """Turn by an angle."""
        _ev3.motor_run_angle(self.port, angle, speed, stop)
        if wait:
            self.wait()

    def run_target(self, position, speed=360, stop=Stop.HOLD, wait=True):
        """Turn to a position."""
        _ev3.motor_run_target(self.port, position, speed, stop)
        if wait:
            self.wait()

    def run_time(self, time_ms, speed=360, stop=Stop.BRAKE, wait=True):
        """Turn for some time."""
        _ev3.motor_run_time(self.port, time_ms, speed, stop)
        if wait:
            self.wait()

    def wait(self, timeout_ms=0):
        """Wait until the motor stops. False when the time is up (0 = no limit)."""
        return _ev3.motor_wait(self.port, timeout_ms)

    def stop(self, stop=Stop.BRAKE):
        """End the movement."""
        _ev3.motor_stop(self.port, stop)

    def hold(self):
        """Stop and keep the position."""
        _ev3.motor_stop(self.port, Stop.HOLD)

    def reset_position(self, position=0):
        """The present angle becomes the position."""
        _ev3.motor_reset_position(self.port, position)

    def set_ramp(self, up_ms, down_ms):
        """Time to reach the maximum speed and to stop from it. 0 is the default, half a second."""
        _ev3.motor_set_ramp(self.port, up_ms, down_ms)

    def on_stop(self, callback):
        """Call callback(position) from another thread after every movement."""
        seen = [_ev3.motor_wait_stops(self.port, -1, 0)]

        def listen():
            _ev3.motor_wait_stops(self.port, seen[0], 0)
            seen[0] += 1
            callback(self.position)
        _background(listen)


def wait_all_stopped(motors, timeout_ms=0):
    """Wait for several motors, e.g. wait_all_stopped([left, right]). False when the time is
    up (0 = no limit)."""
    return _ev3.motor_wait_all(sum({1 << m.port - Port.A for m in motors}), timeout_ms)


class DriveBase:
    """Robot with two driven wheels. Positive angles turn left. The moves wait for the end
    unless wait is False. When one motor is missing, the other one stops, too."""

    def __init__(self, left, right, wheel_diameter=56.0, axle_track=114.0):
        """The sizes are in millimetres, the axle track is the distance of the wheels."""
        self._drive = _ev3.drive_create(left.port, right.port, wheel_diameter, axle_track)

    def drive(self, speed, turn_rate=0):
        """Drive until stop() or another move: millimetres and degrees per second."""
        _ev3.drive_run(self._drive, speed, turn_rate)

    def straight(self, distance, speed=200, stop=Stop.BRAKE, wait=True):
        """Drive straight, with a negative distance back."""
        _ev3.drive_straight(self._drive, distance, speed, stop)
        if wait:
            self.wait()

    def turn(self, angle, turn_rate=90, stop=Stop.BRAKE, wait=True):
        """Turn on the spot."""
        _ev3.drive_turn(self._drive, angle, turn_rate, stop)
        if wait:
            self.wait()

    def arc(self, radius, angle, speed=200, stop=Stop.BRAKE, wait=True):
        """Drive a part of a circle that lies left, with a negative radius right."""
        _ev3.drive_arc(self._drive, radius, angle, speed, stop)
        if wait:
            self.wait()

    def stop(self, stop=Stop.BRAKE):
        """Stop the robot."""
        _ev3.drive_stop(self._drive, stop)

    def wait(self, timeout_ms=0):
        """Wait for the end of a move. False when the time is up (0 = no limit)."""
        return _ev3.drive_wait(self._drive, timeout_ms)

    @property
    def is_running(self):
        """A move has not ended yet."""
        return _ev3.drive_is_running(self._drive)

    @property
    def distance(self):
        """Millimetres since reset()."""
        return _ev3.drive_get_distance(self._drive)

    @property
    def angle(self):
        """Degrees since reset()."""
        return _ev3.drive_get_angle(self._drive)

    def reset(self):
        """Set distance and angle to zero."""
        _ev3.drive_reset(self._drive)


# ---------------------------------------------------------------- sensors

class Sensor:
    """Any sensor. The classes below are easier for the common ones: every reading switches
    the sensor to the mode that it needs, which takes about 0.2 s when the mode changes."""

    def __init__(self, port):
        """Waits for a sensor that is plugged in but not ready yet, e.g. right after the start."""
        self.port = port
        _ev3.sensor_open(port, 5000)

    @property
    def is_connected(self):
        """False when the sensor was unplugged."""
        return _ev3.sensor_connected(self.port)

    @property
    def name(self):
        """Name of the driver, e.g. "lego-ev3-color"."""
        return _ev3.sensor_get_name(self.port)

    @property
    def mode(self):
        """Name of the mode, e.g. "COL-REFLECT". Assign one of modes to change it."""
        return _ev3.sensor_get_mode(self.port)

    @mode.setter
    def mode(self, name):
        _ev3.sensor_set_mode(self.port, name)

    @property
    def modes(self):
        """Names of all modes."""
        return _ev3.sensor_get_modes(self.port).split()

    @property
    def units(self):
        """Unit of the values, e.g. "cm". Empty when there is none."""
        return _ev3.sensor_get_units(self.port)

    def value(self, index=0):
        """One value of the mode as a whole number."""
        return _ev3.sensor_get_value(self.port, index)

    def float_value(self, index=0):
        """One value with its decimal places, in units."""
        return _ev3.sensor_get_float_value(self.port, index)

    def values(self):
        """All values of the mode."""
        return _ev3.sensor_get_values(self.port)

    def command(self, name):
        """Send a command of the driver, e.g. a calibration."""
        _ev3.sensor_command(self.port, name)


class TouchSensor(Sensor):
    """Touch sensor of the EV3 or NXT."""

    @property
    def is_pressed(self):
        """Is the button pressed?"""
        return _ev3.touch_is_pressed(self.port)


class ColorSensor(Sensor):
    """Color sensor of the EV3."""

    @property
    def color(self):
        """Color of the surface, one of the constants of Color."""
        return _ev3.color_get_color(self.port)

    @property
    def reflected(self):
        """Reflected light, 0 to 100 %."""
        return _ev3.color_get_reflected(self.port)

    @property
    def ambient(self):
        """Light of the surroundings, 0 to 100 %."""
        return _ev3.color_get_ambient(self.port)

    @property
    def rgb(self):
        """Red, green and blue, 0 to 1020."""
        return _ev3.color_get_rgb(self.port)


class UltrasonicSensor(Sensor):
    """Ultrasonic sensor of the EV3 or NXT."""

    @property
    def distance(self):
        """Millimetres, 2550 if there is nothing."""
        return _ev3.ultrasonic_get_distance(self.port)

    @property
    def is_other_sensor_present(self):
        """Is another ultrasonic sensor working near?"""
        return _ev3.ultrasonic_is_other_sensor_present(self.port)


class GyroSensor(Sensor):
    """Gyroscope of the EV3."""

    @property
    def angle(self):
        """Degrees since reset()."""
        return _ev3.gyro_get_angle(self.port)

    @property
    def rate(self):
        """Degrees per second."""
        return _ev3.gyro_get_rate(self.port)

    def reset(self):
        """Set the angle to zero. The robot must not move."""
        _ev3.gyro_reset(self.port)


class InfraredSensor(Sensor):
    """Infrared sensor of the EV3 and its remote control. Channels are 1 to 4."""

    @property
    def proximity(self):
        """Distance of an obstacle, 0 to 100 %. 100 is about 70 cm."""
        return _ev3.infrared_get_proximity(self.port)

    def beacon(self, channel=1):
        """(heading from -25 to 25, distance from 0 to 100) or None when it is not seen."""
        return _ev3.infrared_get_beacon(self.port, channel)

    def button(self, channel=1):
        """Pressed button of the remote control: 0 none, 1 red up, 2 red down, 3 blue up,
        4 blue down, 5 to 8, 10 and 11 two at once, 9 beacon."""
        return _ev3.infrared_get_button(self.port, channel)


class LightSensor(Sensor):
    """Light sensor of the NXT."""

    @property
    def reflected(self):
        """Reflected light, 0 to 100 %."""
        return _ev3.light_get_reflected(self.port)

    @property
    def ambient(self):
        """Light of the surroundings, 0 to 100 %."""
        return _ev3.light_get_ambient(self.port)


class SoundSensor(Sensor):
    """Sound sensor of the NXT."""

    @property
    def level(self):
        """Loudness, 0 to 100 %."""
        return _ev3.loudness_get_level(self.port)


def find_sensor(kind):
    """The first connected sensor of a class, e.g. find_sensor(ColorSensor)."""
    number = (Sensor, TouchSensor, ColorSensor, UltrasonicSensor, GyroSensor,
              InfraredSensor, LightSensor, SoundSensor).index(kind)
    for port in range(4):
        found = _ev3.sensor_detect_type(port)
        if found == number or found and not number:
            return kind(port)
    raise OSError("no %s is connected" % kind.__name__)


# ---------------------------------------------------------------- brick

class Buttons:
    """Buttons of the brick."""

    @staticmethod
    def pressed():
        """List of the pressed buttons, see Button."""
        mask = _ev3.button_get_pressed()
        return [b for b in range(6) if mask >> b & 1]

    @staticmethod
    def is_pressed(button):
        """Is the button pressed?"""
        return _ev3.button_get_pressed() >> button & 1 == 1

    @staticmethod
    def wait(timeout_ms=0):
        """Wait for the next press and return the button, None when the time is up (0 = no limit)."""
        button = _ev3.button_wait(timeout_ms)
        return None if button < 0 else button

    @staticmethod
    def on_event(callback):
        """Call callback(button, pressed) from another thread."""
        def listen():
            event = _ev3.button_wait_event(0)
            callback(event & 15, event >= 16)
        _background(listen)


class Leds:
    """Lights under the buttons."""

    @staticmethod
    def set(left, right=None):
        """Colors of LedColor. With one color both lights have it."""
        _ev3.led_set(left, left if right is None else right)

    @staticmethod
    def off():
        """Turn the lights off."""
        _ev3.led_set(0, 0)


class Sound:
    """Speaker of the brick. It plays one thing at a time, a new sound ends the previous one."""

    @staticmethod
    def beep(count=1):
        """Short tones."""
        _ev3.sound_beep(count)

    @staticmethod
    def play_tone(frequency, time_ms, volume=-1, wait=True):
        """One tone, the frequency 0 is a pause. A negative volume is the one from the settings."""
        (_ev3.sound_play_tone if wait else _ev3.sound_start_tone)(frequency, time_ms, volume)

    @staticmethod
    def play_file(path, wait=True):
        """Play a WAV or RSF file. False if stop() ended it."""
        if (_ev3.sound_play_file if wait else _ev3.sound_start_file)(path):
            return True
        error = _ev3.sound_last_error()
        if error:
            raise OSError(error)
        return False

    @staticmethod
    def is_playing():
        """A sound is playing."""
        return _ev3.sound_is_playing()

    @staticmethod
    def wait(timeout_ms=0):
        """Wait for the end of the sound. False when the time is up (0 = no limit)."""
        return _ev3.sound_wait(timeout_ms)

    @staticmethod
    def stop():
        """End the sound immediately."""
        _ev3.sound_stop()

    @staticmethod
    def volume():
        """Volume from the settings, 0 to 100 %."""
        return _ev3.sound_get_volume()

    @staticmethod
    def set_volume(percent):
        """0 to 100 %, also for the menu."""
        _ev3.sound_set_volume(percent)


class Display:
    """The screen with 178 x 128 pixels, the point 0, 0 is in the upper left corner. Drawings
    appear after update(). Parts outside the screen are left out."""
    WIDTH, HEIGHT = 178, 128

    @staticmethod
    def clear():
        """Erase the drawing."""
        _ev3.display_clear()

    @staticmethod
    def update():
        """Show the drawing."""
        _ev3.display_update()

    @staticmethod
    def text(x, y, text, invert=False):
        """Text, a character has 8 x 8 pixels. Letters with accents lose them."""
        _ev3.display_text(x, y, str(text), invert)

    @staticmethod
    def pixel(x, y, black=True):
        """One point."""
        _ev3.display_pixel(x, y, black)

    @staticmethod
    def line(x0, y0, x1, y1, black=True):
        """Line between two points."""
        _ev3.display_line(x0, y0, x1, y1, black)

    @staticmethod
    def rect(x, y, width, height, fill=False, black=True):
        """Rectangle with its upper left corner at x, y."""
        _ev3.display_rect(x, y, width, height, fill, black)

    @staticmethod
    def circle(x, y, radius, fill=False, black=True):
        """Circle around the point x, y."""
        _ev3.display_circle(x, y, radius, fill, black)

    @staticmethod
    def bitmap(x, y, width, height, data):
        """Picture with one bit for a pixel, the lowest bit is left. Rows start at a new byte."""
        if width < 0 or height < 0 or len(data) < (width + 7) // 8 * height:
            raise ValueError("the bitmap is too short")
        _ev3.display_bitmap(x, y, width, height, data)


class Battery:
    """Battery of the brick."""

    @staticmethod
    def voltage_mv():
        """Voltage in millivolts."""
        return _ev3.battery_get_voltage_mv()

    @staticmethod
    def current_ma():
        """Current in milliamperes."""
        return _ev3.battery_get_current_ma()

    @staticmethod
    def percentage():
        """Charge estimated from the voltage, 0 to 100 %."""
        return _ev3.battery_get_percentage()

    @staticmethod
    def is_rechargeable():
        """Is it the rechargeable battery of LEGO?"""
        return _ev3.battery_is_rechargeable()


# ---------------------------------------------------------------- network

def _net(*words):
    request = "\t".join([w.replace("\t", " ") for w in words])
    return [line.split("\t") for line in _ev3.net_call(request).split("\n") if line]


def _on(value):
    return "1" if value else "0"


# Network that was found by Wifi.scan(). The signal is in dBm, e.g. -50 is strong.
WifiNetwork = namedtuple("WifiNetwork", ("name", "signal", "secured", "saved", "connected"))

# Device that was found by Bluetooth.scan(). The kind is like "computer" or "phone", network
# says that it shares its network.
BluetoothDevice = namedtuple("BluetoothDevice", ("address", "name", "paired", "connected", "signal", "kind", "network"))

# Somebody who wants to pair with the brick. The same code must be on both devices.
PairingRequest = namedtuple("PairingRequest", ("name", "code"))


class Connection:
    """Text messages between bricks and computers. One message is one line, so a computer
    needs only a common TCP socket. Made by Network.connect(), Network.accept() and
    Bluetooth.open_serial(). It can be used with "with"."""

    def __init__(self, number):
        self._number = number

    @property
    def is_open(self):
        """False when the connection has ended."""
        return _ev3.net_is_open(self._number)

    @property
    def address(self):
        """Address of the other side."""
        return _ev3.net_get_address(self._number)

    def send(self, text):
        """Send a message of one line."""
        _ev3.net_send(self._number, str(text))

    def wait(self, timeout_ms=0):
        """Wait for a message. False when the time is up (0 = no limit)."""
        return _ev3.net_wait(self._number, timeout_ms)

    def receive(self, timeout_ms=0):
        """The next message, None when the time is up (0 = no limit). OSError when the
        other side has closed the connection."""
        return _ev3.net_receive(self._number) if self.wait(timeout_ms) else None

    def close(self):
        """End the connection."""
        _ev3.net_close(self._number)

    def __enter__(self):
        return self

    def __exit__(self, *error):
        self.close()


class Network:
    """Network of the brick: Wi-Fi, USB and Bluetooth together."""
    PORT = 5000

    @staticmethod
    def status():
        """Everything about the network, the keys are like "net.ip"."""
        return {row[0]: row[1] for row in _net("status") if len(row) > 1}

    @staticmethod
    def address():
        """IP address or None."""
        return Network.status().get("net.ip") or None

    @staticmethod
    def is_connected():
        """Has the brick an address?"""
        return Network.address() is not None

    @staticmethod
    def name():
        """Other computers see the brick as <name>.local."""
        return Network.status().get("host.name")

    @staticmethod
    def set_name(name):
        """Change the name of the brick."""
        _net("host", "name", name)

    @staticmethod
    def use_dhcp():
        """The Wi-Fi gets its address from the router."""
        _net("ip", "dhcp")

    @staticmethod
    def set_address(address, netmask, gateway="", dns=""):
        """Permanent address of the Wi-Fi."""
        _net("ip", "static", address, netmask, gateway, dns)

    @staticmethod
    def connect(host, port=PORT, timeout_ms=10000):
        """Connect to a program on a brick or a computer, e.g. connect("ev3.local")."""
        return Connection(_ev3.net_connect(host, port, timeout_ms))

    @staticmethod
    def accept(port=PORT, timeout_ms=0):
        """Wait until somebody connects. None when the time is up (0 = no limit)."""
        number = _ev3.net_accept(port, timeout_ms)
        return None if number < 0 else Connection(number)


class Wifi:
    """Wi-Fi of the brick, with an adapter in the USB port."""

    @staticmethod
    def is_available():
        """Is an adapter connected?"""
        return Network.status().get("wifi.state") != "missing"

    @staticmethod
    def is_enabled():
        """Is the Wi-Fi on?"""
        return Network.status().get("wifi.on") == "1"

    @staticmethod
    def set_enabled(on):
        """Turn the Wi-Fi on or off."""
        _net("wifi", "enable", _on(on))

    @staticmethod
    def is_connected():
        """Is the brick in a network?"""
        return Network.status().get("wifi.state") == "connected"

    @staticmethod
    def network():
        """Name of the network or None."""
        return Network.status().get("wifi.ssid") or None

    @staticmethod
    def address():
        """IP address or None."""
        return Network.status().get("wifi.ip") or None

    @staticmethod
    def scan():
        """Search for networks, returns a list of WifiNetwork. The signal is in dBm."""
        return [WifiNetwork(r[0], int(r[1]), r[2] == "1", r[3] == "1", r[4] == "1") for r in _net("wifi", "scan")]

    @staticmethod
    def connect(name, password=""):
        """Without a password a saved or an open network is used."""
        _net("wifi", "connect", name, password)

    @staticmethod
    def disconnect():
        """Leave the network."""
        _net("wifi", "disconnect")

    @staticmethod
    def forget(name):
        """Delete a saved network."""
        _net("wifi", "forget", name)


def _devices(rows):
    return [BluetoothDevice(r[0], r[1], r[2] == "1", r[3] == "1", int(r[4]), r[5], r[6] == "1") for r in rows]


class Bluetooth:
    """Bluetooth of the brick."""

    @staticmethod
    def is_available():
        """Does Bluetooth work?"""
        return Network.status().get("bt.state") != "missing"

    @staticmethod
    def is_enabled():
        """Is Bluetooth on?"""
        return Network.status().get("bt.on") == "1"

    @staticmethod
    def set_enabled(on):
        """Turn Bluetooth on or off."""
        _net("bt", "enable", _on(on))

    @staticmethod
    def is_visible():
        """Can other devices find the brick?"""
        return Network.status().get("bt.visible") == "1"

    @staticmethod
    def set_visible(on):
        """Show the brick to other devices."""
        _net("bt", "visible", _on(on))

    @staticmethod
    def is_connected():
        """Is a device connected?"""
        return Network.status().get("bt.state") == "connected"

    @staticmethod
    def name():
        """Name that other devices see."""
        return Network.status().get("bt.name")

    @staticmethod
    def set_name(name):
        """Change the name."""
        _net("bt", "name", name)

    @staticmethod
    def address():
        """Address of the brick, like 00:16:53:01:02:03."""
        return Network.status().get("bt.address")

    @staticmethod
    def scan(seconds=11):
        """Search for devices, returns a list of BluetoothDevice. The signal is in dBm."""
        return _devices(_net("bt", "scan", str(seconds)))

    @staticmethod
    def devices():
        """The known devices, without searching."""
        return _devices(_net("bt", "list"))

    @staticmethod
    def pair(address, pin=""):
        """A PIN is needed only by old devices, like the NXT."""
        _net("bt", "pair", address, pin)

    @staticmethod
    def pairing_request():
        """PairingRequest of somebody who wants to pair with the brick, or None. The same
        code must be on both devices."""
        status = Network.status()
        return PairingRequest(status["bt.request"], status.get("bt.code", "")) if status.get("bt.request") else None

    @staticmethod
    def answer(accept):
        """Answer to pairing_request()."""
        _net("bt", "answer", _on(accept))

    @staticmethod
    def connect(address, service=""):
        """The service is "network", "serial" or empty for the first one that the device
        has. Returns the one that is used."""
        return _net("bt", "connect", address, service)[0][0]

    @staticmethod
    def disconnect(address):
        """End the connection."""
        _net("bt", "disconnect", address)

    @staticmethod
    def forget(address):
        """Remove the pairing."""
        _net("bt", "forget", address)

    @staticmethod
    def open_serial():
        """Connection over the serial port of the connected device."""
        return Connection(_ev3.net_open_serial())


class Usb:
    """USB connection with a computer."""

    @staticmethod
    def mode():
        """auto, ncm, rndis, serial or off"""
        return Network.status().get("usb.mode")

    @staticmethod
    def set_mode(mode):
        """Change the mode."""
        _net("usb", "mode", mode)

    @staticmethod
    def is_connected():
        """Is a computer connected?"""
        return Network.status().get("usb.state") == "connected"
