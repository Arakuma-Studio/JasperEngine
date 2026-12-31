package com.jaspergameengine.jasperengine;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;

public class UserSettings {
    private static final String PREFS_FILE_NAME = "UserSettings";
    // SharedPreferences has no double: setDoubleForKey stores its bits as a long. Beside every long
    // this entry says which of the two it is ("l5", "d4611686018427387904"); it counts only while it
    // names the stored long, so a long of a build that did not write it stays "unknown"
    private static final String LONG_TYPE_PREFIX = "__jasper_type__:";
    private final SharedPreferences sharedPref;

    public UserSettings(final Activity activity) {
        sharedPref = activity.getSharedPreferences(PREFS_FILE_NAME, Context.MODE_PRIVATE);
    }

    // The engine's getters: a letter for the stored type and the value (AndroidSettingText.h reads
    // it), null when the key is not stored. wanted: the letter of the type asked for, tried first
    // (getAll copies every setting)
    public String getTextForKey(String key, char wanted) {
        try {
            final Object value = storedValue(key, wanted);
            if (value == null) return null;
            if (value instanceof String) return "s" + value;
            if (value instanceof Boolean) return "b" + value;
            if (value instanceof Integer) return "i" + value;
            if (value instanceof Float) return "f" + Float.floatToRawIntBits((Float) value);
            if (value instanceof Long) {
                final String type = sharedPref.getString(LONG_TYPE_PREFIX + key, "");
                return type.equals("l" + value) || type.equals("d" + value) ? type : "?" + value;
            }
        } catch (Exception ex) {
            ex.printStackTrace();
        }

        return null;
    }

    private Object storedValue(String key, char wanted) {
        if (!sharedPref.contains(key)) return null;
        try {
            switch (wanted) {
                case 'b': return sharedPref.getBoolean(key, false);
                case 'i': return sharedPref.getInt(key, 0);
                case 'l': case 'd': return sharedPref.getLong(key, 0);
                case 'f': return sharedPref.getFloat(key, 0.0f);
                default: return sharedPref.getString(key, null);
            }
        } catch (ClassCastException ex) {
            return sharedPref.getAll().get(key);   // stored with another type
        }
    }

    // The typed getters are for Java code of the game
    public boolean getBoolForKey(String key, boolean defaultValue) {
        try {
            return sharedPref.getBoolean(key, defaultValue);
        } catch (Exception ex) {
            ex.printStackTrace();
        }

        return defaultValue;
    }

    public int getIntegerForKey(String key, int defaultValue) {
        try {
            return sharedPref.getInt(key, defaultValue);
        } catch (Exception ex) {
            ex.printStackTrace();
        }

        return defaultValue;
    }

    public long getLongForKey(String key, long defaultValue) {
        try {
            return sharedPref.getLong(key, defaultValue);
        } catch (Exception ex) {
            ex.printStackTrace();
        }

        return defaultValue;
    }

    public float getFloatForKey(String key, float defaultValue) {
        try {
            return sharedPref.getFloat(key, defaultValue);
        } catch (Exception ex) {
            ex.printStackTrace();
        }

        return defaultValue;
    }

    public double getDoubleForKey(String key, double defaultValue) {
        // SharedPreferences doesn't support double, using long to store
        try {
            return Double.longBitsToDouble(sharedPref.getLong(key, Double.doubleToRawLongBits(defaultValue)));
        } catch (Exception ex) {
            ex.printStackTrace();
        }

        return defaultValue;
    }

    public String getStringForKey(String key, String defaultValue) {
        try {
            return sharedPref.getString(key, defaultValue);
        } catch (Exception ex) {
            ex.printStackTrace();
        }

        return defaultValue;
    }

    public void setBoolForKey(String key, boolean value) {
        sharedPref.edit().putBoolean(key, value).apply();
    }

    public void setIntegerForKey(String key, int value) {
        sharedPref.edit().putInt(key, value).apply();
    }

    public void setLongForKey(String key, long value) {
        putTypedLong(key, value, "l");
    }

    private void putTypedLong(String key, long value, String type) {
        sharedPref.edit().putLong(key, value).putString(LONG_TYPE_PREFIX + key, type + value).apply();
    }

    public void setFloatForKey(String key, float value) {
        sharedPref.edit().putFloat(key, value).apply();
    }

    public void setDoubleForKey(String key, double value) {
        // SharedPreferences doesn't support double, using long to store
        putTypedLong(key, Double.doubleToRawLongBits(value), "d");
    }

    public void setStringForKey(String key, String value) {
        sharedPref.edit().putString(key, value).apply();
    }

    public void removeKey(String key) {
        sharedPref.edit().remove(key).remove(LONG_TYPE_PREFIX + key).apply();
    }

    public boolean hasKey(String key) {
        try {
            return sharedPref.contains(key);
        } catch (Exception ex) {
            ex.printStackTrace();
        }

        return false;
    }

    public void removeAllKeys() {
        sharedPref.edit().clear().apply();
    }

    // commit() writes synchronously, after every apply() still pending
    public boolean save() {
        try {
            return sharedPref.edit().commit();
        } catch (Exception ex) {
            ex.printStackTrace();
        }

        return false;
    }
}
