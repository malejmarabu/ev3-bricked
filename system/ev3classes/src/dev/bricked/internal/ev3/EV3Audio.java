package dev.bricked.internal.ev3;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

import dev.bricked.hardware.Audio;
import dev.bricked.internal.io.EV3NativeBridge;
import dev.bricked.utility.Delay;

/**
 * Sound of the brick. Files can be WAV (8 or 16 bits, mono or stereo, any sample
 * rate) or RSF of the LEGO software.
 */
public class EV3Audio implements Audio
{
    private static final int C2 = 523;
    private static final int NOTE_RATE = 8000;

    private static final EV3Audio singleton = new EV3Audio();

    private EV3Audio()
    {
    }

    public static Audio getAudio()
    {
        return singleton;
    }

    /** {@inheritDoc} */
    @Override
    public void systemSound(int aCode)
    {
        switch (aCode)
        {
        case BEEP:
            playTone(600, 200);
            break;
        case DOUBLE_BEEP:
            playTone(600, 150);
            Delay.msDelay(50);
            playTone(600, 150);
            break;
        case ASCENDING:
            for (int i = 4; i < 8; i++)
                playTone(C2 * i / 4, 100);
            break;
        case DESCENDING:
            for (int i = 7; i > 3; i--)
                playTone(C2 * i / 4, 100);
            break;
        case BUZZ:
            playTone(100, 500);
            break;
        default:
            break;
        }
    }

    /** A negative volume does not depend on the volume of the brick. */
    private static int absolute(int vol)
    {
        return vol < 0 ? -vol : vol * EV3NativeBridge.soundGetVolume() / 100;
    }

    /** {@inheritDoc} Waits until the tone ends. */
    @Override
    public void playTone(int aFrequency, int aDuration, int aVolume)
    {
        EV3NativeBridge.soundStartTone(aFrequency, aDuration, absolute(aVolume));
        Delay.msDelay(aDuration);
    }

    /** {@inheritDoc} */
    @Override
    public void playTone(int freq, int duration)
    {
        playTone(freq, duration, VOL_MAX);
    }

    /**
     * Plays a file and waits until it ends.
     *
     * @return 0, or -1 when the file cannot be played; the reason is printed
     */
    @Override
    public int playSample(File file, int vol)
    {
        int volume = EV3NativeBridge.soundGetVolume();
        int wanted = absolute(vol);
        if (wanted != volume)
            EV3NativeBridge.soundSetVolume(wanted);
        try
        {
            String error = EV3NativeBridge.soundStartFile(file.getPath());
            if (error != null)
            {
                System.err.println(error);
                return -1;
            }
            EV3NativeBridge.soundWait(0);
            return 0;
        }
        finally
        {
            if (wanted != volume)
                EV3NativeBridge.soundSetVolume(volume);
        }
    }

    /** {@inheritDoc} */
    @Override
    public int playSample(File file)
    {
        return playSample(file, VOL_MAX);
    }

    /** {@inheritDoc} The samples have 8 bits without a sign. */
    @Override
    public int playSample(byte[] data, int offset, int len, int sampleRate, int vol)
    {
        // /tmp is in the memory, the card is not used
        File file = new File("/tmp/sound-" + System.nanoTime() + ".wav");
        try
        {
            try (FileOutputStream out = new FileOutputStream(file))
            {
                out.write(header(len, sampleRate));
                out.write(data, offset, len);
            }
            return playSample(file, vol) == 0 ? len : -1;
        }
        catch (IOException e)
        {
            System.err.println("Cannot play: " + e.getMessage());
            return -1;
        }
        finally
        {
            file.delete();
        }
    }

    private static byte[] header(int len, int rate)
    {
        byte[] h = new byte[44];
        text(h, 0, "RIFF");
        number(h, 4, 36 + len);
        text(h, 8, "WAVEfmt ");
        number(h, 16, 16);
        number(h, 20, 1 | 1 << 16);    // PCM, 1 channel
        number(h, 24, rate);
        number(h, 28, rate);
        number(h, 32, 1 | 8 << 16);    // 1 byte per sample, 8 bits
        text(h, 36, "data");
        number(h, 40, len);
        return h;
    }

    private static void text(byte[] h, int at, String s)
    {
        for (int i = 0; i < s.length(); i++)
            h[at + i] = (byte) s.charAt(i);
    }

    private static void number(byte[] h, int at, int value)
    {
        for (int i = 0; i < 4; i++)
            h[at + i] = (byte) (value >> 8 * i);
    }

    /**
     * Play a note with attack, decay, sustain and release shape. The instrument
     * has 5 numbers: length of the attack, length of the decay, how much the volume
     * falls in the decay and in the sustain (of 9000), and length of the release.
     * The lengths are in 2 ms.
     *
     * @param inst Instrument definition
     * @param freq The note to play (in Hz)
     * @param len  The duration of the note (in ms)
     */
    @Override
    public void playNote(int[] inst, int freq, int len)
    {
        int steps = Math.max(1, len / 2);
        int attack = Math.min(Math.max(1, inst[0]), steps);
        int decay = Math.min(Math.max(0, inst[1]), steps - attack);
        int release = Math.min(Math.max(0, inst[4]), steps - attack - decay);
        int sustain = steps - attack - decay - release;

        final int perStep = NOTE_RATE / 500;
        byte[] data = new byte[steps * perStep];
        int[] sine = new int[256];
        for (int i = 0; i < 256; i++)
            sine[i] = (int) Math.round(127 * Math.sin(i * Math.PI / 128));

        int phase = 0;
        int phaseStep = (int) (((long) freq << 24) / NOTE_RATE);
        int vol = 0;
        int at = 0;
        for (int i = 0; i < steps; i++)
        {
            if (i < attack)
                vol += 9000 / attack;
            else if (i < attack + decay)
                vol -= inst[2] / decay;
            else if (i < attack + decay + sustain)
                vol -= inst[3] / sustain;
            else
                vol -= vol / (steps - i);
            if (vol < 0)
                vol = 0;
            for (int j = 0; j < perStep; j++)
            {
                data[at++] = (byte) (128 + sine[(phase >> 16) & 0xff] * vol / 9000);
                phase += phaseStep;
            }
        }
        playSample(data, 0, data.length, NOTE_RATE, VOL_MAX);
    }

    /**
     * Set the volume of the brick, also for the menu and other programs
     * @param vol 0-100
     */
    @Override
    public void setVolume(int vol)
    {
        EV3NativeBridge.soundSetVolume(Math.max(0, Math.min(VOL_MAX, vol)));
    }

    /**
     * Get the volume of the brick
     * @return 0-100
     */
    @Override
    public int getVolume()
    {
        return EV3NativeBridge.soundGetVolume();
    }

    /** The volume is kept by the menu, so there is nothing to load. */
    @Override
    public void loadSettings()
    {
    }
}
