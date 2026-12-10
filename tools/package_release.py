"""Package two full 0x0 BINs and two app-only 0x10000 updates. No device access."""
from package_full_release import main
from package_update_release import generate
if __name__=='__main__':
    generate(main())
