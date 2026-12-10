"""Numerical, format and malformed-input checks. No external dependencies."""
import base64
import hashlib
import json
import math
import os
import struct
import unittest
from pathlib import Path

from basis import FAMILIES, RELEASES
from generate import HERE, MANIFEST, TAPS, WAVES, generate, index

SHIPPED = HERE.parent.parent/'windows/engine/data/lens-profiles'
# The traced lenses' atlases are not in the repository (atlas-manifest.json
# holds their SHA-256): read them from FLX_ATLASES, where generate.py
# --output wrote them, or trace them here (about a minute each).
TRACED = Path(os.environ['FLX_ATLASES']) if os.environ.get('FLX_ATLASES') else None
DESIGNS = json.loads((HERE/'designs.json').read_bytes())
_atlases = {}


def atlas_bytes(key):
    if key not in _atlases:
        if key in DESIGNS:
            path = TRACED/(key+'.flxpsf') if TRACED else None
            _atlases[key] = (path.read_bytes() if path and path.exists() else
                             (json.dumps(generate(DESIGNS[key]),ensure_ascii=False,separators=(',',':'))+'\n').encode())
        else:
            _atlases[key] = (SHIPPED/(key+'.flxpsf')).read_bytes()
    return _atlases[key]


def load(key):
    return json.loads(atlas_bytes(key))


def menu_keys():
    shipped = [p.stem for p in SHIPPED.glob('*.flxpsf')]
    return sorted(set(shipped) | set(DESIGNS))
from pack_raster import pack


def asymmetric_fixture():
    # Deliberately synthetic; two opposite sensor azimuths have different PSFs.
    center=[0,0,0,0,4,0,0,0,0]
    outer=[0,0,0,0,1,3,0,0,0]
    return dict(name='Synthetic directional pupil',category='artistic',source='Original test fixture',
                license='GPL-3.0-only',attribution='FLX test suite',assumptions='Synthetic 3x3 impulse grids',
                fieldDegrees=15,focalLengthMm=50,focusM=[2],aperture=[4],azimuthDeg=[0,180],field=[0,1],
                signedDefocus=[0,1],wavelengthNm=[550],taps=16,
                kernels=[dict(pixels=p,pitchMm=.4,throughput=.75)
                         for p in (center,center,center,outer,center,center,center,center)])


class OpticsChecks(unittest.TestCase):
    def test_dispersion(self):
        for nd,vd in [(1.67125,48),(1.689,30.9)]:
            f,d,c=(index(nd,vd,w) for w in WAVES)
            self.assertAlmostEqual(d,nd)
            self.assertAlmostEqual((d-1)/(f-c),vd)

    def test_files(self):
        designs=DESIGNS
        manifest=json.loads(MANIFEST.read_bytes())
        self.assertEqual(set(manifest),set(designs))
        for key,d in designs.items():
            self.assertEqual(hashlib.sha256(atlas_bytes(key)).hexdigest(),manifest[key],key)
            # traced lenses are not shipped as files any more
            self.assertFalse((SHIPPED/(key+'.flxpsf')).exists(),key)
            p=load(key)
            self.assertEqual(p['opticalDesign'],d)
            self.assertLess(abs(p['focalLengthMm']/d['focalMm']-1),d.get('nominalFocalTolerance',.005))
            raw=base64.b64decode(p['payload'],validate=True)
            self.assertEqual(hashlib.sha256(raw).hexdigest(),p['payloadSha256'])
            total=math.prod(len(p[axis]) for axis in ['aperture','focusM','signedDefocus','field','wavelengthNm'])*len(p.get('softFocus',[1]))
            n=d.get('taps',TAPS)
            self.assertEqual(len(raw),6*n*total)
            taps=list(struct.iter_unpack('<hhH',raw))
            for start in range(0,len(taps),n):
                node=taps[start:start+n]
                self.assertGreater(sum(t[2] for t in node),.25*65535)
                self.assertLessEqual(sum(t[2] for t in node),65535+n)
                self.assertLessEqual(max(math.hypot(x,y) for x,y,_ in node),32768)

    def test_starter_pupils(self):
        profiles = {key: load(key) for key in menu_keys() if key[0].isdigit()}
        designs = DESIGNS
        self.assertEqual(set(profiles), {m.key for m in FAMILIES} | {k for k in designs if k[0].isdigit()} |
                         {m.key for m,key,_ in RELEASES if not key})

        def spot(key, field=0, signed=-1, wave=1, aperture=0):
            p = profiles[key]
            index = (((aperture*len(p['field'])+field)*len(p['signedDefocus'])+
                      p['signedDefocus'].index(signed))*len(p['wavelengthNm'])+wave)
            n = p['taps']
            raw = base64.b64decode(p['payload'], validate=True)
            self.assertEqual(hashlib.sha256(raw).hexdigest(), p['payloadSha256'])
            return [(x*p['supportMm']/32767, y*p['supportMm']/32767, w/65535)
                    for x,y,w in struct.iter_unpack('<hhH', raw[6*n*index:6*n*(index+1)]) if w]

        def rim(spot):
            edge = max(math.hypot(x,y) for x,y,_ in spot)
            return sum(w for x,y,w in spot if math.hypot(x,y) > 0.8*edge)/sum(w for _,_,w in spot)

        def variance(spot, axis):
            mass = sum(p[2] for p in spot)
            center = sum(p[axis]*p[2] for p in spot)/mass
            return sum((p[axis]-center)**2 * p[2] for p in spot)/mass

        self.assertLess(rim(spot('01-apodized-stf')), 0.15)
        self.assertGreater(rim(spot('02-soap-bubble')), 0.75)
        off = spot('03-petzval',field=2)
        self.assertGreater(variance(off,1)/variance(off,0), 8)
        self.assertLess(sum(w for _,_,w in spot('04-ultra-fast',field=2)), 0.55)
        self.assertGreater(sum(w for _,_,w in spot('04-ultra-fast',field=2,aperture=2)), 0.75)
        soft = spot('05-soft-focus',signed=0)
        core = sum(w for x,y,w in soft if math.hypot(x,y)<0.005)
        self.assertTrue(0.6 < core < 0.8)
        self.assertGreater(max(math.hypot(x,y) for x,y,_ in soft), 1)
        self.assertEqual(spot('06-modern-apo',wave=0),spot('06-modern-apo',wave=2))
        ana = spot('07-anamorphic')
        self.assertAlmostEqual(math.sqrt(variance(ana,1)/variance(ana,0)), 2, delta=0.1)
        self.assertEqual(profiles['07-anamorphic']['offsetFrame'],'sensor')
        ring = [math.hypot(x,y) for x,y,_ in spot('08-mirror')]
        self.assertTrue(0.50 < min(ring)/max(ring) < 0.56)
        self.assertLess(rim(spot('09-sonnar')),rim(spot('09-sonnar',signed=1)))
        center = variance(spot('10-tessar',signed=0),0)
        self.assertGreater(variance(spot('10-tessar',signed=0,field=2),0),2*center)

    def test_lens_character(self):
        traced = ['1902-zeiss-tessar-75','1932-zeiss-sonnar-50','1956-nikkor-n-50',
                  '1978-minolta-varisoft-85','1983-olympus-reflex-500']
        for key in traced:
            c = load(key)['character']
            self.assertEqual(len(c['distortion']), len(load(key)['field']), key)
            self.assertEqual(c['distortion'][0], 0, key)
            # Lateral colour of real lenses: well under a percent of the half diagonal.
            self.assertLess(max(abs(v) for row in c['lateralColour'] for v in row), .002, key)
        self.assertLess(load('1956-nikkor-n-50')['character']['distortion'][-1], -.03)
        self.assertGreater(load('1932-zeiss-sonnar-50')['character']['distortion'][-1], .01)
        # Uncoated lenses scatter far more than multicoated ones.
        self.assertGreater(load('1932-zeiss-sonnar-50')['character']['veilingGlare'],
                           20*load('1978-minolta-varisoft-85')['character']['veilingGlare'])
        self.assertNotIn('character', load('10-tessar'))
        self.assertNotIn('distortion', load('2013-zeiss-otus-55')['character'])

    def test_real_lenses(self):
        menu = [k for k in menu_keys() if not (k[:2].isdigit() and k[2] == '-')
                and k not in ('tronnier-50','litten-triplet','crown-singlet')]
        # Oldest first, then the three look models.
        real = [k for k in menu if not k.startswith('art-')]
        self.assertTrue(real and all(k[:4].isdigit() for k in real))
        self.assertEqual(real, sorted(real, key=lambda k: k[:4]))
        self.assertEqual(menu[-3:], ['art-1-petzval','art-2-trioplan','art-3-anamorphic'])
        profiles = {k: load(k) for k in menu}
        for key, p in profiles.items():
            # Real lenses name their release year; look models what they are based on.
            if key.startswith('art-'):
                self.assertRegex(p['description'], r'^Based on ', key)
            else:
                self.assertRegex(p['name'], r' \((1[89]|20)[0-9][0-9]\)$', key)
                self.assertRegex(p['description'], r'^A lens of (1[89]|20)[0-9][0-9] .*Known', key)
                self.assertIn(p['description'][10:14], p['name'], key)

        def spot(key, field=0, signed=-1, aperture=0, focus=0, wave=1, ring=-1):
            # ring: the soft-focus ring position (default its softest)
            p = profiles[key]
            nf, nd, nw, na, nz = (len(p[a]) for a in ('field','signedDefocus','wavelengthNm','aperture','focusM'))
            ring = ring % len(p.get('softFocus', [1]))
            i = (((((ring*nz+focus)*na+aperture % na)*nf+field % nf)*nd+p['signedDefocus'].index(signed))*nw+wave)
            raw = base64.b64decode(p['payload'])[6*p['taps']*i:6*p['taps']*(i+1)]
            return [(x*p['supportMm']/32767, y*p['supportMm']/32767, w/65535)
                    for x,y,w in struct.iter_unpack('<hhH', raw) if w]
        mass = lambda s: sum(w for *_,w in s)
        # The f/1.1 lens clips its corner bundle wide open (cat's eye) but not stopped down.
        self.assertLess(mass(spot('1956-nikkor-n-50', field=-1)), .4)
        self.assertGreater(mass(spot('1956-nikkor-n-50', field=-1, aperture=-1)), .95)
        # The mirror lens has a hollow out-of-focus ring.
        ring = [math.hypot(x,y) for x,y,_ in spot('1983-olympus-reflex-500')]
        self.assertGreater(min(ring)/max(ring), .4)
        # The STF passes (2.8/4.5)^2 of the light at f/2.8 and dims the rim.
        self.assertAlmostEqual(mass(spot('1999-minolta-stf-135')), (2.8/4.5)**2, delta=.01)
        # Focal lengths follow the patents.
        for key, focal in [('1932-zeiss-sonnar-50',50),('1956-nikkor-n-50',50),('1983-olympus-reflex-500',500)]:
            self.assertAlmostEqual(profiles[key]['focalLengthMm'], focal, delta=.002*focal)
        # In its soft state the Varisoft spreads a focused point far more than the Sonnar.
        def radius(s):
            return sorted(math.hypot(x,y) for x,y,_ in s)[len(s)//2]
        self.assertGreater(radius(spot('1978-minolta-varisoft-85', signed=0)),
                           3*radius(spot('1932-zeiss-sonnar-50', signed=0)))
        # Its soft-focus ring at the sharp position removes most of that spread.
        self.assertLess(radius(spot('1978-minolta-varisoft-85', signed=0, ring=0)),
                        .3*radius(spot('1978-minolta-varisoft-85', signed=0)))

    def test_raster_centroid(self):
        p=pack(asymmetric_fixture())
        raw=base64.b64decode(p['payload'])
        stride=6*p['taps']
        samples=list(struct.iter_unpack('<hhH',raw[3*stride:4*stride]))
        avg=sum(x*w for x,y,w in samples)/sum(w for x,y,w in samples)*p['supportMm']/32767
        self.assertAlmostEqual(avg,.3,places=4)
        self.assertAlmostEqual(sum(w for x,y,w in samples)/65535,.75,places=4)
        self.assertEqual(p['azimuthDeg'],[0,180])
        self.assertEqual(p['category'],'artistic')

    def test_library(self):
        # every menu lens has the lens list's data (check_library.py)
        from check_library import problems
        self.assertEqual(problems(), [])

    def test_reject_invalid(self):
        for key,value in [('azimuthDeg',[0,360]),('taps',0),('license',''),('category','unknown'),('kernels',[])]:
            f=asymmetric_fixture()
            f[key]=value
            with self.assertRaises(ValueError):
                pack(f)
        for curve in ([[[1,.5],[1,.5]]],[[[1]]],[[[1,0]]],[[[1,1.2]]],[[1,.5]]):
            f=asymmetric_fixture()
            f['relativeIllumination']=curve
            with self.assertRaises(ValueError):
                pack(f)
        f=asymmetric_fixture()
        f['relativeIllumination']=[[[1,.5]]]
        self.assertEqual(pack(f)['relativeIllumination'],[[[1,.5]]])
        f=asymmetric_fixture()
        f['kernels'][0]['pixels']=[-1]*9
        with self.assertRaises(ValueError):
            pack(f)


if __name__=='__main__':
    unittest.main()
