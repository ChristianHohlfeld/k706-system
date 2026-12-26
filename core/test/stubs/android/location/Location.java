package android.location;

/** Test-Stub mit den von SpeedLimit genutzten Feldern. */
public class Location {
    public double lat, lon; public float acc = 4, speed = -1, bearing = -1, bearingAcc = 5;
    public Location(String p) {}
    public double getLatitude() { return lat; }
    public double getLongitude() { return lon; }
    public boolean hasAccuracy() { return acc >= 0; }
    public float getAccuracy() { return acc; }
    public boolean hasSpeed() { return speed >= 0; }
    public float getSpeed() { return speed; }
    public boolean hasBearing() { return bearing >= 0; }
    public float getBearing() { return bearing; }
    public boolean hasBearingAccuracy() { return bearingAcc >= 0; }
    public float getBearingAccuracyDegrees() { return bearingAcc; }
}
