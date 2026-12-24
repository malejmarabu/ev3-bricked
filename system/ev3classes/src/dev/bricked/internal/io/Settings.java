package dev.bricked.internal.io;

import java.io.FileInputStream;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.Properties;

public class Settings {
	
	private static Properties props = new Properties();
	private static final String PROPS_FILE = "/home/root/bricked/settings.properties";
	
	static {
		try (FileInputStream in = new FileInputStream(PROPS_FILE)) {
			props.load(in);
		} catch (FileNotFoundException e) {
			// Nothing has been stored yet
		} catch (IOException e) {
			System.err.println("Failed to load properties file");
		}
	}

	public static void setProperty(String key, String value) {
		props.setProperty(key, value);
		try (FileOutputStream out = new FileOutputStream(PROPS_FILE)) {
			props.store(out, null);
		} catch (IOException e) {
			System.err.println("Failed to store properties");
		}	
	}

	public static String getProperty(String key, String defaultValue) {
		return props.getProperty(key, defaultValue);
	}

}
