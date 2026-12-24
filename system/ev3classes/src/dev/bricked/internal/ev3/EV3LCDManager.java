package dev.bricked.internal.ev3;

import java.io.Closeable;
import java.util.ArrayList;
import java.util.Arrays;

import dev.bricked.internal.io.EV3NativeBridge;
import dev.bricked.internal.io.Hardware;
import dev.bricked.utility.Delay;


/**
 * This class provides management of a set of LCD layers.<br>
 * Each layer can be used as the frame buffer for text/graphics output. Layers can be
 * made visible or invisible. If more than one layer is visible the layers will be
 * combined and will overlay each other on the display. Layers are named and this
 * name can be used to access the layer. 
 * @author andy
 *
 */
public class EV3LCDManager
{
    public static final int DEFAULT_REFRESH_PERIOD = 250;
    protected final static int HW_MEM_WIDTH = ((EV3LCD.SCREEN_WIDTH + 31)/32)*4; // width of HW Buffer in bytes
    protected final static int LCD_HW_BUFFER_LENGTH = HW_MEM_WIDTH*EV3LCD.SCREEN_HEIGHT;
    protected boolean autoRefresh = true;
    protected long refreshTime = 0;
        
    protected byte [] hwBuffer = new byte[LCD_HW_BUFFER_LENGTH];
    protected byte [] shown;  // what is on the display now
    private static LCDUpdate updateThread;
    protected static EV3LCDManager localLCDManager = new EV3LCDManager();
    protected ArrayList<LCDLayer> layers = new ArrayList<LCDLayer>();
    protected volatile LCDLayer [] visibleLayers = new LCDLayer[0];
    static
    {
        Runtime.getRuntime().addShutdownHook(new Thread() {
            @Override
            public void run() {localLCDManager.closeAll();}
        });
    }

    public EV3LCDManager()
    {
        Hardware.require();
        EV3NativeBridge.lcdInit();
        if (updateThread == null) {
            updateThread = new LCDUpdate();
            updateThread.start();
        }
    }

    /**
     * The actual layer object. provides a basic container for the frame buffer.
     * @author andy
     *
     */
    static public class LCDLayer implements Closeable
    {
        protected byte [] displayBuf = null;
        protected boolean visible = false;
        protected boolean autoRefresh = true;
        protected String name;
        protected int openCnt = 0;

        /**
         * Create the layer and give it a name
         * @param name the name of the layer
         */
        public LCDLayer(String name)
        {
            this.name = name;
        }

        /**
         * Open the layer making it available for use
         */
        public synchronized void open()
        {
            if (openCnt++ == 0)
            {
                displayBuf = new byte[EV3LCD.LCD_BUFFER_LENGTH];
                setVisible(true);
            }
        }

        /**
         * Close the layer, closed layers can not be written to.
         */
        @Override
        public synchronized void close()
        {
            if (openCnt <= 0)
                throw new IllegalStateException("layer is not open");
            if (openCnt == 1)
            {
                setVisible(false);
                displayBuf = null;
            }
            openCnt--;
        }

        /**
         * Check to see if the layer is open
         * @return
         */
        public synchronized boolean isOpen()
        {
            return openCnt > 0;
        }

        /**
         * Set the layer visibility
         * @param visible
         */
        public synchronized void setVisible(boolean visible)
        {
            this.visible = visible;
            localLCDManager.buildVisibleList();
        }

        /**
         * Get the layer visibility
         * @return
         */
        public synchronized boolean isVisible()
        {
            return visible;
        }

        /**
         * Return the display buffer for this layer
         * @return the byte array that contains the display frame buffer
         */
        public synchronized byte[] getDisplay()
        {
            if (!isOpen())
                throw new IllegalStateException("Layer is not open");
            return displayBuf;
        }

        /**
         * Get the name of this layer
         * @return the name
         */
        public String getName()
        {
            return name;
        }

        /**
         * Set the auto-refresh mode for this layer.
         * If auto-refresh is on then any writes to the display buffer will be
         * flushed to the screen automatically. If off then the application must
         * request a refresh.
         * @param on
         */
        public synchronized void setAutoRefresh(boolean on)
        {
            autoRefresh = on;
            localLCDManager.buildVisibleList();
        }

        /**
         * Get the auto-refresh state for this layer.
         * @return current state
         */
        public synchronized boolean isAutoRefresh()
        {
            return autoRefresh;
        }

        /**
         * Request that the display be updated.
         */
        public void refresh()
        {
            localLCDManager.update();
        }
        
    }

    /**
     * Internal thread used to update the LCD
     * @author andy
     *
     */
    static class LCDUpdate extends Thread
    {
        public LCDUpdate()
        {
            setDaemon(true);
        }

        @Override
        public void run()
        {
            while (true)
            {
                long delay;
                synchronized(localLCDManager)
                {
                    delay = localLCDManager.refreshTime - System.currentTimeMillis();
                    if (delay <= 0)
                    {
                        if (localLCDManager.autoRefresh && localLCDManager.visibleLayers.length > 0)
                            localLCDManager.update();
                        delay = DEFAULT_REFRESH_PERIOD;
                    }
                }
                Delay.msDelay(delay);
            }
        }
    }

    /**
     * return the LCD manager object
     * @return the manager
     */
    public static EV3LCDManager getLocalLCDManager()
    {
        return localLCDManager;
    }

    /**
     * Helper function locate the named layer.
     * @param name
     * @return
     */
    protected LCDLayer findLayer(String name)
    {
        for(LCDLayer l : layers)
            if (l.getName().equals(name))
                return l;
        return null;
    }

    /**
     * Return the requested layer.
     * @param name the name of the layer to be located
     * @return The layer
     */
    public synchronized LCDLayer getLayer(String name)
    {
        LCDLayer l = findLayer(name);
        if (l == null)
            throw new IllegalArgumentException("Layer does not exist " + name);
        return l;
    }

    /**
     * return an array containing all of the current layers
     * @return array of layers
     */
    public LCDLayer[] getLayers()
    {
        return layers.toArray(new LCDLayer[layers.size()]);
    }

    /**
     * Create a new layer with the provided name.
     * @param name the layer name
     * @return the layer
     */
    public synchronized LCDLayer newLayer(String name)
    {
        if (findLayer(name) != null)
            throw new IllegalArgumentException("Layer already exists " + name);
        LCDLayer l = new LCDLayer(name);
        layers.add(l);
        return l;
    }

    /**
     * Helper function. Build a list of layers that should be displayed.
     */
    protected synchronized void buildVisibleList()
    {
        int visCnt = 0;
        for(LCDLayer l : layers)
            if (l.visible && l.displayBuf != null)
                visCnt++;
        LCDLayer [] vis = new LCDLayer[visCnt];
        visCnt = 0;
        autoRefresh = false;
        for(LCDLayer l : layers)
            if (l.visible && l.displayBuf != null)
            {
                vis[visCnt++] = l;
                autoRefresh |= l.autoRefresh;
            }
        visibleLayers = vis; 
        update();
    }

    /**
     * Helper method. Copy all of the visible layers to the HW screen
     */
    synchronized protected void update()
    {
        Arrays.fill(hwBuffer, (byte) 0);
        for (LCDLayer layer : visibleLayers)
            for (int row = 0; row < EV3LCD.SCREEN_HEIGHT; row++)
                for (int col = 0; col < EV3LCD.SCREEN_MEM_WIDTH; col++)
                    hwBuffer[row*HW_MEM_WIDTH + col] |= layer.displayBuf[row*EV3LCD.SCREEN_MEM_WIDTH + col];
        // drawing is the slow part and mostly nothing has changed
        if (!Arrays.equals(hwBuffer, shown))
        {
            EV3NativeBridge.lcdFlush(hwBuffer, 0, EV3LCD.SCREEN_HEIGHT - 1);
            shown = hwBuffer.clone();
        }
        refreshTime = System.currentTimeMillis() + DEFAULT_REFRESH_PERIOD;
    }

    /**
     * Close all open layers.
     */
    protected void closeAll()
    {
        for(LCDLayer l : layers)
            while (l.isOpen())
                l.close(); 
    }

    /**
     * Return the contents of the hardware display.
     * @return
     */
    public byte[] getHWDisplay() 
    {
        byte[] buffer = new byte[EV3LCD.LCD_BUFFER_LENGTH];
        for(int row = 0; row < EV3LCD.SCREEN_HEIGHT; row++)
        {
            System.arraycopy(hwBuffer, row*HW_MEM_WIDTH, buffer, row*EV3LCD.SCREEN_MEM_WIDTH, EV3LCD.SCREEN_MEM_WIDTH);
        }
        return buffer;
    }    
}
