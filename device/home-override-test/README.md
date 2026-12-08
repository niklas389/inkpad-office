# Home screen override test

Proves that `monitor.app` starts `/mnt/ext1/system/bin/bookshelf.app` instead of the stock home screen. The device behaves exactly as before.

Install: connect USB, copy the `system` folder from this zip onto the device drive root (merge with the existing `system` folder), eject, reboot.

Check:
1. Home screen looks and works as usual (Home key, opening apps).
2. `system/bin/home-override.log` exists on the device drive and contains one block per start (expected argument `-i` at boot).
3. Optional: close the home screen via the task manager; a new log block should appear when monitor restarts it.

Undo: delete `system/bin/bookshelf.app` and reboot.

If the home screen does not appear: connect USB, delete the file, reboot.
