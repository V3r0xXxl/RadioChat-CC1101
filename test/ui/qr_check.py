import json, sys, cv2, numpy as np
data = json.load(open(sys.argv[1]))
det = cv2.QRCodeDetectorAruco() if len(sys.argv) > 3 else cv2.QRCodeDetector()
bad = 0
for d in data:
    n = d['size']; scale = 8 if n < 100 else int(sys.argv[2]) if len(sys.argv) > 2 else 6; q = 4
    img = np.full(((n + 2*q)*scale,)*2, 255, np.uint8)
    for y, r in enumerate(d['rows']):
        for x, c in enumerate(r):
            if c == '1':
                img[(y+q)*scale:(y+q+1)*scale, (x+q)*scale:(x+q+1)*scale] = 0
    val, pts, _ = det.detectAndDecode(img)
    ok = val == d['text']
    bad += (not ok)
    print('v%-2d len=%-5d %s' % (d['version'], len(d['text'].encode()), 'OK' if ok else 'FAIL (got %r)' % val[:30]))
sys.exit(1 if bad else 0)
