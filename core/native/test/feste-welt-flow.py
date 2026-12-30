#!/usr/bin/env python3
"""LK flow in building zones, same 150/.02/5 and 21px/3 levels as the supplied flow.py.
Warnings are evidence to review, never an automatic claim that buildings changed identity.
"""
import json
from pathlib import Path
import sys
try:
    import cv2
    import numpy as np
except ImportError:
    print("UNGEPRUEFT: optischer Fluss braucht cv2/numpy (offline nicht installiert)")
    raise SystemExit(4)
cv2.setNumThreads(1)
out = Path(sys.argv[1])
report = {}
for folder in sorted(out.iterdir()):
    frames = sorted(folder.glob("frame-*.ppm"), key=lambda p: int(p.stem.split("-")[-1])) if folder.is_dir() else []
    if not frames:
        continue
    # Insets are in the finished 1280x720 cockpit, excluding HUD and map.
    zones = [(330, 100, 550, 265, -1), (700, 100, 885, 265, 1)]
    if folder.name.startswith("vektor"):
        zones = [(520, 195, 735, 350, -1), (890, 195, 1085, 350, 1)]
    if folder.name.startswith("flutlicht"):
        zones = [(320, 165, 550, 340, -1), (710, 165, 885, 340, 1)]
    previous = None
    rows, warnings = [], []
    for i, file in enumerate(frames):
        gray = cv2.imread(str(file), cv2.IMREAD_GRAYSCALE)
        if previous is not None:
            row = []
            for x0,y0,x1,y1,sign in zones:
                a,b = previous[y0:y1,x0:x1], gray[y0:y1,x0:x1]
                pts = cv2.goodFeaturesToTrack(a,150,.02,5)
                value = None
                if pts is not None:
                    q,valid,_ = cv2.calcOpticalFlowPyrLK(a,b,pts,None,winSize=(21,21),maxLevel=3)
                    valid = valid.ravel()==1
                    if valid.any():
                        value = float(np.median((q-pts)[valid][:,0,0]))*sign
                row.append(value)
            # Original diagnostic threshold: outward horizontal flow below -0.4 px/frame.
            if any(v is not None and v < -.4 for v in row):
                warnings.append(i)
            rows.append(row)
        previous = gray
    report[folder.name] = {"transitions":len(rows),"flow":rows,"review_frames":warnings,
                           "missing_zone_samples":sum(v is None for r in rows for v in r)}
(out / "flow.json").write_text(json.dumps(report,indent=2)+"\n")
print("FLOW", {k:{"transitions":v["transitions"],"warnings":len(v["review_frames"]),"missing":v["missing_zone_samples"]} for k,v in report.items()})
# Missing features or flagged frames require review. Do not silently pass.
raise SystemExit(1 if not report or any(v["review_frames"] or v["missing_zone_samples"] for v in report.values()) else 0)
