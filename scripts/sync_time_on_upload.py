Import("env")
import time
import sys

def sync_time_after_upload(source, target, env):
    upload_port = env.get("UPLOAD_PORT")
    if not upload_port:
        upload_port = env.AutodetectUploadPort()
    
    if not upload_port:
        print("[SYNC_TIME] No COM port detected to sync time.")
        return

    print(f"\n[SYNC_TIME] Upload complete. Waiting 1.5s for ESP32-S3 to boot...")
    time.sleep(1.5)

    try:
        import serial
        ser = serial.Serial()
        ser.port = upload_port
        ser.baudrate = 115200
        ser.dtr = True
        ser.rts = False
        ser.timeout = 1
        ser.open()
        
        utc_ts = int(time.time())
        cmd = f"TIME {utc_ts}\n".encode("utf-8")
        ser.write(cmd)
        ser.flush()
        time.sleep(0.2)
        ser.close()
        print(f"[SYNC_TIME] Successfully sent PC UTC timestamp {utc_ts} to {upload_port}!\n")
    except Exception as e:
        print(f"[SYNC_TIME] Could not send sync command: {e}")

env.AddPostAction("upload", sync_time_after_upload)
