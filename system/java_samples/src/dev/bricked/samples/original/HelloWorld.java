package dev.bricked.samples.original;
import dev.bricked.hardware.BrickFinder;
import dev.bricked.hardware.Button;
import dev.bricked.hardware.Sound;
import dev.bricked.hardware.lcd.Font;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.utility.Delay;

public class HelloWorld
{
    public static void main(String[] args)
    {
        //System.out.println("Running...");
        GraphicsLCD g = BrickFinder.getDefault().getGraphicsLCD();
        final int SW = g.getWidth();
        final int SH = g.getHeight();
        Button.LEDPattern(4);
        Sound.beepSequenceUp();
        
        g.setFont(Font.getLargeFont());
        g.drawString("leJOS/EV3", SW/2, SH/2, GraphicsLCD.BASELINE|GraphicsLCD.HCENTER);
        Button.LEDPattern(3);
        Delay.msDelay(4000);
        Button.LEDPattern(5);
        g.clear();
        g.refresh();
        Sound.beepSequence();
        Delay.msDelay(500);
        Button.LEDPattern(0);
    }
}
