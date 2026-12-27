"""PEO • FPV 无人机."""
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'camera'))
from camera_layout import camera_app

app, PREVIEW_STATES = camera_app(HERE, bodycam=False)

if __name__ == '__main__':
    app.main()
