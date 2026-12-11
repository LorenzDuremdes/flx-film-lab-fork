#include "PsfAtlas.h"
#include "LensTracer.h"
#include "ContentHash.h"
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {
constexpr int maxFile = 12 * 1024 * 1024;
void require(bool valid, const char *why) {
    if (!valid) throw std::runtime_error(why);
}
QByteArray readFile(const QString &path) {
    QFile f(path);
    require(f.open(QIODevice::ReadOnly), "Cannot open the lens profile.");
    require(f.size() > 0 && f.size() <= maxFile, "Lens profile exceeds the 12 MiB limit or is empty.");
    auto bytes = f.read(maxFile+1);
    require(bytes.size() == f.size(), "Incomplete lens profile.");
    return bytes;
}
QString overrideDirectory;
QString userDir() {
    return overrideDirectory.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/lens-profiles"
                                      : overrideDirectory;
}
QString digest(const QByteArray &bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}
struct Profile {
    PsfInfo info;
    std::vector<double> focus, aperture, azimuth, field, defocus, wave;
    std::vector<double> soft{1}; // soft-focus ring positions, 0 sharp to 1 softest; one node without a ring
    int taps;
    bool sensorCoordinates, preserveCore;
    double supportPerDiagonal, diagonalMm, fieldDegrees, focalLengthMm;
    std::vector<double> illumination; // optional, focus x aperture x field
    QByteArray payload;
};
std::vector<double> axis(const QJsonObject &o, const char *key, double lo, double hi) {
    std::vector<double> out;
    auto values = o.value(key).toArray();
    require(!values.isEmpty() && values.size() <= 16, "Invalid atlas axis length.");
    for (const auto &v : values) {
        double n = v.toDouble();
        require(v.isDouble() && std::isfinite(n) && n >= lo && n <= hi && (out.empty() || n > out.back()),
                "Atlas axes must be finite, increasing and in range.");
        out.push_back(n);
    }
    return out;
}
// withRays false reads the profile's description alone (a menu entry), not
// its packed rays: the lens cache's index files (infoPath) have none.
Profile parse(const QByteArray &bytes, const QString &id, bool withRays = true) {
    auto o = QJsonDocument::fromJson(bytes).object();
    require(o.value("format").toString()=="flx-psf-atlas" && o.value("version").toDouble()==1,
            "Unsupported lens profile format or version.");
    auto string = [&](const char *key) {
        auto s = o.value(key).toString().trimmed();
        require(!s.isEmpty() && s.size() <= 4096, "Missing or excessive profile metadata.");
        return s;
    };
    Profile p;
    p.info = {id,string("name"),string("category"),string("attribution"),string("source"),string("license"),string("assumptions")};
    // Optional: release year and what the lens is known for.
    require(!o.contains("description") || (o.value("description").isString() &&
            o.value("description").toString().size() <= 4096), "Invalid profile description.");
    p.info.description = o.value("description").toString().trimmed();
    require(QStringList{"measured","patent-simulation","published-prescription","historical-reconstruction",
                        "generic-design","artistic"}.contains(p.info.category),
            "Unknown provenance category.");
    require(o.value("supportMm").toDouble()>0 && o.value("focalLengthMm").toDouble()>0 &&
            o.value("fieldDegrees").toDouble()>0 && o.value("fieldDegrees").toDouble()<90,"Invalid optical scale.");
    const double halfDiagonal = o.value("focalLengthMm").toDouble() *
        std::tan(o.value("fieldDegrees").toDouble() * 0.0174532925199433);
    p.diagonalMm = 2 * halfDiagonal;
    p.focalLengthMm = o.value("focalLengthMm").toDouble();
    p.supportPerDiagonal = o.value("supportMm").toDouble() / p.diagonalMm;
    require(std::isfinite(p.supportPerDiagonal) && p.supportPerDiagonal > 0, "Invalid profile image scale.");
    p.focus=axis(o,"focusM",0.001,1e6); p.aperture=axis(o,"aperture",0.1,512);
    p.field=axis(o,"field",0,1); p.defocus=axis(o,"signedDefocus",-1,1); p.wave=axis(o,"wavelengthNm",350,800);
    p.azimuth = o.contains("azimuthDeg") ? axis(o,"azimuthDeg",0,360) : std::vector<double>{0};
    if (o.contains("softFocus")) {
        p.soft = axis(o,"softFocus",0,1);
        require(p.soft.size() >= 2, "A soft-focus ring needs at least two positions.");
        p.info.softFocusRing = true;
    }
    require(p.azimuth.back()<360, "Azimuth nodes wrap at 360 degrees.");
    p.info.apertureMin=p.aperture.front(); p.info.apertureMax=p.aperture.back();
    p.info.diagonalMm=p.diagonalMm;
    p.info.focalLengthMm=p.focalLengthMm;
    p.info.focusMin=p.focus.front(); p.info.focusMax=p.focus.back();
    p.info.defaultPupilShading = o.value("defaultPupilShading").toDouble(0);
    // a traced patent example's declared axial reach (generate.py axial_gate)
    p.info.axialLimitF = o.value("opticalDesign").toObject().value("axialLimit").toObject().value("fNumber").toDouble(0);
    require(!o.contains("defaultPupilShading") || (o.value("defaultPupilShading").isDouble() &&
            p.info.defaultPupilShading >= 0 && p.info.defaultPupilShading <= 100), "Invalid default pupil shading.");
    require(!o.contains("offsetFrame") || o.value("offsetFrame").isString(), "Invalid PSF offset frame.");
    const QString frame = o.value("offsetFrame").toString("radial");
    require(frame == "sensor" || frame == "radial", "Unknown PSF offset frame.");
    p.sensorCoordinates = frame == "sensor";
    require(!o.contains("preserveCore") || o.value("preserveCore").isBool(), "Invalid PSF core flag.");
    p.preserveCore = o.value("preserveCore").toBool();
    p.fieldDegrees = o.value("fieldDegrees").toDouble();
    if (o.contains("character")) {
        const auto c = o.value("character").toObject();
        require(o.value("character").isObject(), "Invalid lens character.");
        auto &lc = p.info.character;
        auto perField = [&](const QJsonArray &values, int column, std::vector<float> &out, double limit) {
            require(size_t(values.size()) == p.field.size(), "Lens character needs one value per field node.");
            for (const auto &v : values) {
                const QJsonValue n = column < 0 ? v : v.toArray().at(column);
                require(n.isDouble() && std::abs(n.toDouble()) <= limit, "Invalid lens character value.");
                out.push_back(float(n.toDouble()));
            }
        };
        if (c.contains("distortion")) perField(c.value("distortion").toArray(), -1, lc.distortion, 0.5);
        if (c.contains("lateralColour")) {
            perField(c.value("lateralColour").toArray(), 0, lc.lateralRed, 0.05);
            perField(c.value("lateralColour").toArray(), 1, lc.lateralBlue, 0.05);
        }
        if (!lc.distortion.empty() || !lc.lateralRed.empty())
            for (double v : p.field) lc.field.push_back(float(v));
        lc.veilingGlare = c.value("veilingGlare").toDouble(0);
        require(lc.veilingGlare >= 0 && lc.veilingGlare <= 0.5, "Invalid veiling glare.");
        if (c.contains("pupil")) {
            const auto pupil = c.value("pupil").toObject();
            lc.hasPupil = true;
            lc.blades = pupil.value("blades").toInt(0);
            lc.bladeCurvature = pupil.value("curvature").toDouble(1);
            lc.obstruction = pupil.value("obstruction").toDouble(0);
            lc.apodization = pupil.value("apodization").toDouble(0);
            lc.apodizationF = pupil.value("apodizationF").toDouble(0);
            require(lc.blades == 0 || (lc.blades >= 3 && lc.blades <= 32), "Invalid iris blade count.");
            require(lc.bladeCurvature >= 0 && lc.bladeCurvature <= 1 && lc.obstruction >= 0 && lc.obstruction < 0.9 &&
                    lc.apodization >= 0 && lc.apodization <= 20 && lc.apodizationF >= 0, "Invalid pupil shape.");
        }
        if (c.contains("colourCast")) {
            const auto cast = c.value("colourCast").toArray();
            require(cast.size() == 3, "Colour cast needs red, green and blue.");
            for (int i = 0; i < 3; ++i) {
                lc.cast[i] = float(cast.at(i).toDouble());
                require(lc.cast[i] >= 0.5f && lc.cast[i] <= 1.5f, "Invalid colour cast.");
            }
        }
    }
    if (o.contains("relativeIllumination")) {
        const auto focusRows = o.value("relativeIllumination").toArray();
        require(size_t(focusRows.size()) == p.focus.size(), "Invalid relative illumination.");
        for (const auto &focusRow : focusRows) {
            const auto apertureRows = focusRow.toArray();
            require(size_t(apertureRows.size()) == p.aperture.size(), "Invalid relative illumination.");
            for (const auto &fieldRow : apertureRows) {
                const auto values = fieldRow.toArray();
                require(size_t(values.size()) == p.field.size(), "Invalid relative illumination.");
                for (const auto &v : values) {
                    const double n = v.toDouble();
                    require(v.isDouble() && n > 0 && n <= 1, "Relative illumination must lie in (0,1].");
                    p.illumination.push_back(n);
                }
            }
        }
    }
    p.taps=o.value("taps").toInt();
    require(p.taps>0 && p.taps<=128,"Invalid number of pupil taps.");
    const size_t count=p.soft.size()*p.focus.size()*p.aperture.size()*p.azimuth.size()*p.field.size()*p.defocus.size()*p.wave.size()*p.taps;
    require(count <= maxFile/8,"Oversized PSF atlas.");
    if (!withRays) return p;
    auto decoded=QByteArray::fromBase64Encoding(o.value("payload").toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    require(bool(decoded) && size_t(decoded.decoded.size())==count*6,"Invalid packed ray data.");
    p.payload=std::move(decoded.decoded);
    require(digest(p.payload)==o.value("payloadSha256").toString(),"Lens profile checksum mismatch.");
    for (size_t i=0;i<count;) {
        unsigned mass=0;
        for (int j=0;j<p.taps;++j,++i) {
            const char *v=p.payload.constData()+6*i;
            const double x=qFromLittleEndian<qint16>(v)/32767., y=qFromLittleEndian<qint16>(v+2)/32767.;
            require(x*x+y*y <= 1.0001,"PSF exceeds declared unit support.");
            mass+=qFromLittleEndian<quint16>(v+4);
        }
        require(mass>0 && mass<=65535u+unsigned(p.taps),"Invalid PSF throughput.");
    }
    return p;
}
QString pathFor(const QString &id) {
    static const QRegularExpression installed("^[0-9a-f]{64}$"), bundled("^builtin:[a-z0-9-]{1,60}$");
    if (installed.match(id).hasMatch()) return userDir()+"/"+id+".flxpsf";
    if (bundled.match(id).hasMatch()) {
        const QString file = id.mid(8) + ".flxpsf";
        return psf::isLegacy(id) ? ":/legacy-lens-profiles/" + file : ":/lens-profiles/" + file;
    }
    return {};
}
struct Bracket { size_t lo, hi; double t; };
Bracket bracket(const std::vector<double> &v,double x) {
    const auto it=std::lower_bound(v.begin(),v.end(),x);
    if (it==v.begin()) return {0,0,0};
    if (it==v.end()) return {v.size()-1,v.size()-1,0};
    size_t i=size_t(it-v.begin());
    return {i-1,i,(x-v[i-1])/(v[i]-v[i-1])};
}
std::shared_ptr<const PsfSlice> sample(const Profile &p,double fno,double metres,double softness) {
    auto result=std::make_shared<PsfSlice>();
    result->taps=p.taps;
    result->supportPerDiagonal=p.supportPerDiagonal;
    result->diagonalMm=p.diagonalMm;
    result->focalLengthMm=p.focalLengthMm;
    result->apertureMax=p.aperture.back();
    result->apertureMin=p.aperture.front();
    result->focusMin=p.focus.front(); result->focusMax=p.focus.back();
    result->character=p.info.character;
    auto &data=result->data;
    const auto nf=p.field.size(), nd=p.defocus.size(), nw=p.wave.size();
    const size_t na=p.azimuth.size();
    const size_t bounds=1+nf+nd+(na>1 ? na : 0);
    data.push_back({float(nf),float(nd),float(bounds+na*nf*nd),float(p.taps)});
    for (double v:p.field) data.push_back({float(v)});
    for (double v:p.defocus) data.push_back({float(v)});
    data[1].y=float(na);
    data[1].z=float(p.sensorCoordinates);
    data[1].w=float(p.preserveCore);
    if (na>1) for (double v:p.azimuth) data.push_back({float(v)});
    data.resize(bounds+na*nf*nd);
    const auto f=bracket(p.focus,metres), a=bracket(p.aperture,fno), r=bracket(p.soft,softness);
    std::vector<double> cellMass(na*nf*nd);
    for (size_t cell=0;cell<na*nf*nd;++cell) {
        float reach=0, reachX=0, reachY=0;
        const size_t first=data.size();
        for (double lambda : {630., 550., 460.}) {
            const auto w=bracket(p.wave,lambda);
            for (int tap=0;tap<p.taps;++tap) {
                Vec4 value{};
                for (int k=0;k<16;++k) {
                    const double mix=(k&1?f.t:1-f.t)*(k&2?a.t:1-a.t)*(k&4?w.t:1-w.t)*(k&8?r.t:1-r.t);
                    if (mix==0) continue;
                    const size_t setting=((k&8?r.hi:r.lo)*p.focus.size()+(k&1?f.hi:f.lo))*p.aperture.size()+(k&2?a.hi:a.lo);
                    const size_t node=(setting*na*nf*nd+cell)*nw+(k&4?w.hi:w.lo);
                    const char *v=p.payload.constData()+6*(node*p.taps+tap);
                    const float mass=float(mix*qFromLittleEndian<quint16>(v+4)/65535.);
                    value.x+=mass*(qFromLittleEndian<qint16>(v)/32767.f);
                    value.y+=mass*(qFromLittleEndian<qint16>(v+2)/32767.f);
                    value.z+=mass;
                }
                if (value.z>0) {
                    const float x=value.x/value.z, y=value.y/value.z;
                    reach=std::max(reach,std::hypot(x,y));
                    reachX=std::max(reachX,std::abs(x));
                    reachY=std::max(reachY,std::abs(y));
                }
                data.push_back(value);
                cellMass[cell]+=value.z/3;
            }
        }
        // Each ray's distance to its nearest neighbour (same colour), in
        // support units, in .w: the shader prefilters each tap only as wide
        // as the rays lie apart there. A pure defocus disc has evenly spread
        // rays; an aberrated PSF packs many into a bright core and spreads
        // the rest into a halo, and the core must stay sharp.
        for (int channel=0;channel<3;++channel) {
            Vec4 *rays=data.data()+first+size_t(channel)*p.taps;
            for (int i=0;i<p.taps;++i) {
                if (rays[i].z<=0) continue;
                const float xi=rays[i].x/rays[i].z, yi=rays[i].y/rays[i].z;
                float nearest=2;
                for (int j=0;j<p.taps;++j) {
                    if (j==i || rays[j].z<=0) continue;
                    nearest=std::min(nearest,std::hypot(rays[j].x/rays[j].z-xi,rays[j].y/rays[j].z-yi));
                }
                rays[i].w=nearest*rays[i].z;   // mass-weighted like x and y, so cell mixing works
            }
        }
        // For a fixed cylindrical pupil the narrow axis sets the isotropic
        // prefilter width. Using the long axis rounds off vertical ovals.
        data[bounds+cell].x=p.sensorCoordinates ? std::min(reachX,reachY) : reach;
    }
    // A lens with spherical aberration focuses its rim rays nearer than its
    // centre, so a little defocus to one side can draw a tighter spot than
    // the in-focus PSF (the Sonnar wide open: 0.25 toward the foreground is
    // about a third smaller at f/2 and 6 m). The focus mask's transition
    // then looked sharper than its sharp area. Outward from the focus on
    // each side, a node no larger than the one before it takes that node's
    // rays instead, so the blur never shrinks away from the focus.
    {
        const size_t rays0=bounds+na*nf*nd, cellSize=size_t(3*p.taps);
        auto spread=[&](size_t cell) {
            const Vec4 *r=data.data()+rays0+cell*cellSize+size_t(p.taps); // 550 nm
            double m=0,x=0,y=0;
            for (int i=0;i<p.taps;++i) { m+=r[i].z; x+=r[i].x; y+=r[i].y; }
            if (m<=0) return 0.0;
            const double cx=x/m, cy=y/m;
            double v=0;
            for (int i=0;i<p.taps;++i)
                if (r[i].z>0) v+=r[i].z*(std::pow(r[i].x/r[i].z-cx,2)+std::pow(r[i].y/r[i].z-cy,2));
            return std::sqrt(v/m);
        };
        size_t zero=0;
        for (size_t d=1;d<nd;++d) if (std::abs(p.defocus[d])<std::abs(p.defocus[zero])) zero=d;
        for (size_t row=0;row<na*nf;++row) {
            for (int side : {-1,1}) {
                size_t kept=row*nd+zero;
                double keptSpread=spread(kept);
                for (long d=long(zero)+side;d>=0 && d<long(nd);d+=side) {
                    const size_t cell=row*nd+size_t(d);
                    const double own=spread(cell);
                    if (own>=keptSpread) { kept=cell; keptSpread=own; continue; }
                    std::copy_n(data.begin()+std::ptrdiff_t(rays0+kept*cellSize),cellSize,
                                data.begin()+std::ptrdiff_t(rays0+cell*cellSize));
                    data[bounds+cell].x=data[bounds+kept].x;
                }
            }
        }
    }
    // Each cell's spread in green after the step above (the RMS distance of
    // its rays from their centroid, support units), one Vec4 per cell after
    // the rays. The shader sizes a spot by it: rays mixed between two
    // defocus nodes can cross, where a curved field or spherical aberration
    // puts the nodes on either side of a focus, and the mixed spot then
    // collapses far below both nodes.
    {
        const size_t rays0=bounds+na*nf*nd, cellSize=size_t(3*p.taps);
        std::vector<Vec4> spreads(na*nf*nd);
        for (size_t cell=0;cell<na*nf*nd;++cell) {
            const Vec4 *r=data.data()+rays0+cell*cellSize+size_t(p.taps);
            double m=0,x=0,y=0,q=0;
            for (int i=0;i<p.taps;++i) {
                if (r[i].z<=0) continue;
                const double px=r[i].x/r[i].z, py=r[i].y/r[i].z;
                m+=r[i].z; x+=r[i].z*px; y+=r[i].z*py; q+=r[i].z*(px*px+py*py);
            }
            spreads[cell].x=m>0 ? float(std::sqrt(std::max(q/m-(x*x+y*y)/(m*m),0.0))) : 0.0f;
        }
        data.insert(data.end(),spreads.begin(),spreads.end());
    }
    // Each cell's transmission, the mean over the colours of its rays' mass,
    // in .w: Pupil shading reads it whole, also where the preview reads only
    // some of the rays.
    for (size_t cell=0;cell<na*nf*nd;++cell) data[bounds+cell].w=float(cellMass[cell]);
    // Relative illumination at the focus plane, stored in each cell's .y (and
    // the pupil clipping part of it in .z) for
    // every defocus node so the shader reads one curve over field (and azimuth).
    const auto focusPlane=bracket(p.defocus,0);
    const double tanField=std::tan(p.fieldDegrees*0.0174532925199433);
    double corner=1;
    for (size_t az=0;az<na;++az) {
        auto mass=[&](size_t field) {
            const size_t row=(az*nf+field)*nd;
            return (1-focusPlane.t)*cellMass[row+focusPlane.lo]+focusPlane.t*cellMass[row+focusPlane.hi];
        };
        const double axisMass=mass(0);
        for (size_t field=0;field<nf;++field) {
            double ri=0;
            if (!p.illumination.empty()) {
                // A supplied curve already includes natural and mechanical losses.
                for (int k=0;k<4;++k) {
                    const double mix=(k&1?f.t:1-f.t)*(k&2?a.t:1-a.t);
                    const size_t setting=(k&1?f.hi:f.lo)*p.aperture.size()+(k&2?a.hi:a.lo);
                    if (mix>0) ri+=mix*p.illumination[setting*nf+field];
                }
            } else {
                // Pupil clipping from the traced transmission, relative to the
                // axis so a uniform T-stop loss does not count, times the
                // cos^4 law at the design's field angle.
                const double clip=axisMass>0 ? std::clamp(mass(field)/axisMass,0.0,1.0) : 1.0;
                const double c=std::cos(std::atan(p.field[field]*tanField));
                ri=clip*c*c*c*c;
            }
            ri=std::clamp(ri,1e-4,1.0);
            if (field==nf-1) corner=std::min(corner,ri);
            // Pupil clipping alone, which Pupil shading must not count again.
            const float clip=float(axisMass>0 ? std::clamp(mass(field)/axisMass,1e-4,1.0) : 1.0);
            for (size_t d=0;d<nd;++d) {
                data[bounds+(az*nf+field)*nd+d].y=float(ri);
                data[bounds+(az*nf+field)*nd+d].z=clip;
            }
        }
    }
    result->cornerEV=std::log2(corner);
    result->content=contentHash(result->data.data(),result->data.size()*sizeof(Vec4));
    return result;
}

// Built-in lenses traced from their prescriptions (tools/optics/designs.json,
// embedded) instead of shipped as atlases. Each is traced once by the C++
// tracer (LensTracer, byte for byte as generate.py) and kept in the lens
// cache next to the imported profiles; a new tracer version or prescription
// gets a new file.
constexpr const char *kTracerVersion = "flx-lens-trace-2";
struct BuiltinDesign {
    lenstrace::Json json;
    QString hash;   // of the tracer version and the prescription: the cache file's name
};
const std::map<QString, BuiltinDesign> &builtinDesigns() {
    static const std::map<QString, BuiltinDesign> designs = [] {
        std::map<QString, BuiltinDesign> out;
        QFile f(":/lens-designs/designs.json");
        if (!f.open(QIODevice::ReadOnly)) return out;
        const QByteArray text = f.readAll();
        try {
            for (auto &[key, design] : lenstrace::designs(std::string_view(text.constData(), size_t(text.size())))) {
                const QByteArray identity = QByteArray(kTracerVersion) + '\n' + QByteArray::fromStdString(lenstrace::dump(design));
                out[QString::fromStdString(key)] = {design, digest(identity).left(16)};
            }
        } catch (const std::exception &) { out.clear(); }
        return out;
    }();
    return designs;
}
const BuiltinDesign *designFor(const QString &id) {
    if (!id.startsWith("builtin:")) return nullptr;
    const auto &designs = builtinDesigns();
    const auto it = designs.find(id.mid(8));
    return it == designs.end() ? nullptr : &it->second;
}
QString cacheDir() {
    return QFileInfo(userDir()).dir().filePath("lens-cache");
}
QString tracedPath(const QString &id, const BuiltinDesign &design) {
    return cacheDir() + "/" + id.mid(8) + "-" + design.hash + ".flxpsf";
}
// A traced lens's menu entry: its atlas without the rays, a few kilobytes,
// so the lens list does not read every traced lens's atlas at each start
// (40 traced lenses took seconds). Made from the atlas after it was read in
// full once; goes with it.
QString infoPath(const QString &atlasPath) {
    return atlasPath.chopped(7) + ".info";
}
void removeTraced(const QString &atlasPath) {
    QFile::remove(atlasPath);
    QFile::remove(infoPath(atlasPath));
}
std::mutex traceMutex;              // one trace at a time; it uses every core
std::atomic<qint64> cacheLimit{0};  // bytes, 0 for none (setCacheLimit)
// Under traceMutex: the lenses prepareAll traced in its last run, which the
// cache's limit does not remove (Settings checks first that they fit).
QSet<QString> preparedPaths;
// A traced lens read from the cache counts as used now, for the cache's
// limit: its access time, which nothing else here reads or sets.
void markUsed(const QString &path) {
    QFile file(path);
    if (file.open(QIODevice::ReadWrite)) file.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileAccessTime);
}
QDateTime lastUsed(const QFileInfo &file) {
    const QDateTime read = file.fileTime(QFileDevice::FileAccessTime), written = file.lastModified();
    return read.isValid() && read > written ? read : written;
}
bool isBaseDesign(const QString &stem);
// Under traceMutex: the lenses used longest ago go until the cache fits its
// limit, never a base lens or `keep`.
void pruneCacheLocked(const QString &keep) {
    const qint64 limit = cacheLimit.load();
    if (limit <= 0) return;
    QFileInfoList files = QDir(cacheDir()).entryInfoList({"*.flxpsf"}, QDir::Files);
    qint64 total = 0;
    for (const QFileInfo &f : files) total += f.size();
    if (total <= limit) return;
    std::sort(files.begin(), files.end(), [](const QFileInfo &a, const QFileInfo &b) { return lastUsed(a) < lastUsed(b); });
    for (const QFileInfo &f : files) {
        if (total <= limit) break;
        const QString name = f.fileName();
        if (f.absoluteFilePath() == QFileInfo(keep).absoluteFilePath()) continue;
        if (preparedPaths.contains(f.absoluteFilePath())) continue;
        if (name.size() > 24 && isBaseDesign(name.chopped(24))) continue;
        const qint64 size = f.size();
        if (QFile::remove(f.absoluteFilePath())) total -= size;
        QFile::remove(infoPath(f.absoluteFilePath()));
    }
}
std::mutex errorMutex;
QHash<QString, QString> traceErrors; // why a lens could not be traced or read
void noteError(const QString &id, const QString &why) {
    std::lock_guard lock(errorMutex);
    if (why.isEmpty()) traceErrors.remove(id); else traceErrors[id] = why;
}
std::map<QString, QByteArray> tracedInMemory; // when the cache cannot be written
bool isTracedLocked(const QString &id, const BuiltinDesign &design) {
    return tracedInMemory.count(id) || QFileInfo::exists(tracedPath(id, design));
}
// The traced atlas of a built-in design: from the cache, or traced now.
QByteArray tracedBytes(const QString &id, const BuiltinDesign &design) {
    std::lock_guard lock(traceMutex);
    if (const auto it = tracedInMemory.find(id); it != tracedInMemory.end()) return it->second;
    const QString path = tracedPath(id, design);
    if (QFileInfo::exists(path)) {
        try {
            QByteArray bytes = readFile(path);
            parse(bytes, id); // a damaged cache file is traced again
            markUsed(path);
            return bytes;
        } catch (const std::exception &) { removeTraced(path); }
    }
    std::string traced;
    try { traced = lenstrace::generate(design.json); }
    catch (const std::exception &error) { throw std::runtime_error(std::string("Cannot trace the lens: ") + error.what()); }
    QByteArray bytes = QByteArray::fromStdString(traced);
    QSaveFile out(path);
    if (QDir().mkpath(cacheDir()) && out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() && out.commit()) {
        // Earlier traces of this lens (an older tracer or prescription).
        const QString stem = id.mid(8);
        for (const QString &old : QDir(cacheDir()).entryList({stem + "-*.flxpsf"}, QDir::Files))
            if (cacheDir() + "/" + old != path && old.size() == stem.size() + 24) removeTraced(cacheDir() + "/" + old);
        pruneCacheLocked(path);
    } else {
        tracedInMemory[id] = bytes;
    }
    return bytes;
}
QByteArray bytesFor(const QString &id) {
    if (const BuiltinDesign *design = designFor(id)) return tracedBytes(id, *design);
    const QString path = pathFor(id);
    require(!path.isEmpty(), "Unknown lens profile.");
    auto bytes = readFile(path);
    require(id.startsWith("builtin:") || digest(bytes) == id, "Lens profile checksum mismatch.");
    return bytes;
}
bool isBaseDesign(const QString &stem) {
    const auto &designs = builtinDesigns();
    const auto it = designs.find(stem);
    if (it == designs.end()) return false;
    const auto *base = it->second.json.find("base");
    return base && base->truthy();
}
// The menu's entry for a built-in design not traced yet, from its
// prescription alone: everything but the character, which the trace finds.
PsfInfo designInfo(const QString &id, const BuiltinDesign &design) {
    const auto &d = design.json;
    auto text = [&](const char *key) { const auto *v = d.find(key); return v ? QString::fromStdString(v->text).trimmed() : QString(); };
    PsfInfo info;
    info.id = id;
    info.name = text("name");
    info.category = text("category");
    info.attribution = text("attribution");
    info.source = text("source");
    info.license = QStringLiteral("GPL-3.0-only (FLX-generated atlas)");
    info.assumptions = text("assumptions");
    info.description = text("description");
    std::vector<double> apertures, focus{1.5, 4};
    for (const auto &v : d.at("apertures").items) apertures.push_back(v.toDouble());
    if (const auto *f = d.find("focusM")) { focus.clear(); for (const auto &v : f->items) focus.push_back(v.toDouble()); }
    require(!apertures.empty() && !focus.empty(), "Invalid lens design.");
    info.apertureMin = apertures.front(); info.apertureMax = apertures.back();
    info.focusMin = focus.front(); info.focusMax = focus.back();
    info.diagonalMm = 2 * lenstrace::focalLengthMm(d) * std::tan(d.at("fieldDegrees").toDouble() * 0.0174532925199433);
    info.focalLengthMm = lenstrace::focalLengthMm(d);
    info.softFocusRing = d.has("softFocus");
    if (const auto *limit = d.find("axialLimit")) if (const auto *f = limit->find("fNumber")) info.axialLimitF = f->toDouble();
    return info;
}
// The lens list's data for the built-in lenses (tools/optics/library.json)
// and the audit's numbers (lens-index.json), keyed by the lens's file stem.
// Read once; neither file is required (the tools run without them).
const QJsonObject &libraryFile(const char *path) {
    static std::mutex mutex;
    static std::map<std::string, QJsonObject> files;
    std::lock_guard lock(mutex);
    auto it = files.find(path);
    if (it == files.end()) {
        QFile f(QString::fromLatin1(path));
        QJsonObject o;
        if (f.open(QIODevice::ReadOnly)) o = QJsonDocument::fromJson(f.readAll()).object();
        it = files.emplace(path, o).first;
    }
    return it->second;
}
void addLibrary(PsfInfo &info) {
    if (!info.id.startsWith("builtin:")) return;
    const QString stem = info.id.mid(8);
    const QJsonObject l = libraryFile(":/lens-designs/library.json").value(stem).toObject();
    auto strings = [](const QJsonValue &v) {
        QStringList out;
        for (const auto &s : v.toArray()) out << s.toString();
        return out;
    };
    info.year = l.value("year").toInt();
    info.maker = l.value("maker").toString();
    info.designer = l.value("designer").toString();
    info.camera = l.value("camera").toString();
    info.madeFor = strings(l.value("madeFor"));
    info.madeForLabel = l.value("madeForLabel").toString();
    info.designType = l.value("designType").toString();
    info.elements = l.value("elements").toInt();
    info.groups = l.value("groups").toInt();
    info.traits = strings(l.value("traits"));
    const QJsonObject patent = l.value("patent").toObject();
    info.patentNumber = patent.value("number").toString();
    info.patentExample = patent.value("example").toString();
    info.patentPublished = patent.value("published").toInt();
    info.productMatch = l.value("productMatch").toString();
    info.baseReason = l.value("baseReason").toString();
    const QJsonArray own = l.value("ownApertures").toArray();
    if (own.size() == 2) {
        info.ownApertureWidest = own[0].toDouble();
        info.ownApertureSmallest = own[1].toDouble();
    }
    // a traced design's "base" is in designs.json (it is traced after install)
    if (const BuiltinDesign *design = designFor(info.id)) {
        const auto *base = design->json.find("base");
        info.base = base && base->truthy();
    } else {
        info.base = l.value("base").toBool();
    }
    const QJsonObject n = libraryFile(":/lens-designs/lens-index.json").value("lenses").toObject().value(stem).toObject();
    info.mtf50PictureOpen = n.value("mtf50PictureOpen").toDouble();
    info.mtf50PictureStopped = n.value("mtf50PictureStopped").toDouble();
    info.mtf50CentreOpen = n.value("mtf50CentreOpen").toDouble();
    info.mtf50CornerOpen = n.value("mtf50CornerOpen").toDouble();
    info.mtf50CentreStopped = n.value("mtf50CentreStopped").toDouble();
    info.mtf50CornerStopped = n.value("mtf50CornerStopped").toDouble();
    info.stoppedF = n.value("stoppedF").toDouble();
    info.cornerEVOpen = n.value("cornerEVOpen").toDouble();
    info.sharpness = n.value("sharpness").toString();
}
// Parsed menu entries, so the menu reads each profile once per session and
// not its rays at every rebuild. Keyed by file, its size and time.
std::mutex infoMutex;
struct CachedInfo { qint64 size = 0; QDateTime modified; PsfInfo info; };
QHash<QString, CachedInfo> infoCache;
PsfInfo infoFor(const QString &id) {
    const BuiltinDesign *design = designFor(id);
    QString path;
    if (design) {
        std::lock_guard lock(traceMutex);
        if (const auto it = tracedInMemory.find(id); it != tracedInMemory.end()) return parse(it->second, id).info;
        path = tracedPath(id, *design);
        if (!QFileInfo::exists(path)) return designInfo(id, *design);
        // its index file, when it is as new as the atlas
        const QFileInfo index(infoPath(path));
        if (index.exists() && index.lastModified() >= QFileInfo(path).lastModified()) {
            try { return parse(readFile(index.filePath()), id, false).info; }
            catch (const std::exception &) { QFile::remove(index.filePath()); }
        }
    } else {
        path = pathFor(id);
        require(!path.isEmpty(), "Unknown lens profile.");
    }
    const QFileInfo file(path);
    {
        std::lock_guard lock(infoMutex);
        const auto it = infoCache.constFind(path);
        if (it != infoCache.constEnd() && it->size == file.size() && it->modified == file.lastModified()) {
            PsfInfo info = it->info;
            info.id = id;
            return info;
        }
    }
    const QByteArray bytes = design ? tracedBytes(id, *design) : bytesFor(id);
    PsfInfo info = parse(bytes, id).info;
    if (design) {
        // the index file for the next start: the atlas without its rays
        QJsonObject o = QJsonDocument::fromJson(bytes).object();
        o.remove("payload");
        QSaveFile out(infoPath(path));
        const QByteArray text = QJsonDocument(o).toJson(QJsonDocument::Compact);
        if (out.open(QIODevice::WriteOnly) && out.write(text) == text.size()) out.commit();
    }
    std::lock_guard lock(infoMutex);
    infoCache.insert(path, {file.size(), file.lastModified(), info});
    return info;
}

}

void psf::setUserDirectory(const QString &path) {
    overrideDirectory=path;
}

bool psf::isLegacy(const QString &id) {
    // Earlier menu entries stay readable for edits that reference them. The
    // current menu lists real lenses (and three labelled look models) instead.
    static const QStringList legacy = {
        "builtin:tronnier-50", "builtin:litten-triplet", "builtin:crown-singlet",
        "builtin:01-apodized-stf", "builtin:02-soap-bubble", "builtin:03-petzval", "builtin:04-ultra-fast",
        "builtin:05-soft-focus", "builtin:06-modern-apo", "builtin:07-anamorphic", "builtin:08-mirror",
        "builtin:09-sonnar", "builtin:10-tessar"};
    return legacy.contains(id);
}

std::vector<PsfInfo> psf::catalog(const QString &currentLegacy) {
    // The built-in lenses, shipped atlases and traced designs together,
    // in file-name order (oldest to newest), then the imported profiles.
    QStringList builtin;
    for (const QString &file : QDir(":/lens-profiles").entryList({"*.flxpsf"},QDir::Files)) builtin << "builtin:"+file.chopped(7);
    for (const auto &entry : builtinDesigns())
        if (!isLegacy("builtin:"+entry.first)) builtin << "builtin:"+entry.first;
    std::sort(builtin.begin(), builtin.end());
    builtin.removeDuplicates();
    QStringList ids = builtin;
    for (const QString &file : QDir(userDir()).entryList({"*.flxpsf"},QDir::Files,QDir::Name)) {
        const QString stem = file.chopped(7);
        static const QRegularExpression installed("^[0-9a-f]{64}$");
        if (installed.match(stem).hasMatch()) ids << stem;
    }
    if (isLegacy(currentLegacy)) ids << currentLegacy;
    std::vector<PsfInfo> result;
    for (const QString &id : ids) {
        try { result.push_back(infoFor(id)); addLibrary(result.back()); }
        catch (const std::exception &) { continue; }
    }
    return result;
}
QString psf::importFile(const QString &path) {
    auto bytes=readFile(path);
    const QString id=digest(bytes);
    parse(bytes,id);
    require(QDir().mkpath(userDir()),"Cannot create the lens profile directory.");
    QSaveFile out(pathFor(id));
    require(out.open(QIODevice::WriteOnly) && out.write(bytes)==bytes.size() && out.commit(),"Cannot save lens profile.");
    return id;
}
bool psf::isReady(const QString &id) {
    const BuiltinDesign *design = designFor(id);
    if (!design) return true;
    // While a trace runs, its file appears only once it is complete.
    std::unique_lock lock(traceMutex, std::try_to_lock);
    if (!lock.owns_lock()) return QFileInfo::exists(tracedPath(id, *design));
    return isTracedLocked(id, *design);
}
namespace {
// The built-in lenses not traced yet: every one, or only the base lenses.
std::vector<std::pair<QString, QString>> untraced(bool all) { // id, name
    std::vector<std::pair<QString, QString>> missing;
    for (const auto &[stem, design] : builtinDesigns()) {
        const QString id = "builtin:" + stem;
        const auto *base = design.json.find("base");
        if ((!all && (!base || !base->truthy())) || psf::isLegacy(id) || psf::isReady(id)) continue;
        const auto *name = design.json.find("name");
        missing.emplace_back(id, name ? QString::fromStdString(name->text) : stem);
    }
    return missing;
}
// Traces `missing` one after another on a worker thread (each trace uses
// every core); `stop`, when given, ends it before the next lens.
void traceInBackground(std::vector<std::pair<QString, QString>> missing, std::shared_ptr<std::atomic<bool>> stop,
                       bool keep, std::function<void(int done, int total, const QString &name)> progress) {
    std::thread([missing = std::move(missing), stop, keep, progress] {
        const int total = int(missing.size());
        int done = 0;
        for (; done < total && !(stop && stop->load()); ++done) {
            if (progress) progress(done, total, missing[size_t(done)].second);
            const QString &id = missing[size_t(done)].first;
            const BuiltinDesign *design = designFor(id);
            if (keep) {
                std::lock_guard lock(traceMutex);
                preparedPaths.insert(QFileInfo(tracedPath(id, *design)).absoluteFilePath());
            }
            // Trace, then read its menu entry once, so the menu needs no parse.
            try { (void)tracedBytes(id, *design); (void)infoFor(id); noteError(id, {}); }
            catch (const std::exception &error) { noteError(id, QString::fromUtf8(error.what())); }
        }
        if (progress) progress(done, total, QString());
    }).detach();
}
}
int psf::prepareBuiltins(std::function<void(int done, int total, const QString &name)> progress) {
    // Only the base lenses: with many lenses, tracing all at the first start
    // took minutes. The rest is traced when first chosen (a second or two),
    // or all at once from Settings (prepareAll).
    auto missing = untraced(false);
    const int count = int(missing.size());
    if (count > 0) traceInBackground(std::move(missing), nullptr, false, std::move(progress));
    return count;
}
int psf::untracedCount() {
    return int(untraced(true).size());
}
int psf::prepareAll(std::shared_ptr<std::atomic<bool>> stop,
                    std::function<void(int done, int total, const QString &name)> progress) {
    auto missing = untraced(true);
    const int count = int(missing.size());
    if (count == 0) return 0;
    {
        std::lock_guard lock(traceMutex);
        preparedPaths.clear();
    }
    traceInBackground(std::move(missing), std::move(stop), true, std::move(progress));
    return count;
}
psf::CacheUsage psf::cacheUsage() {
    CacheUsage usage;
    for (const QFileInfo &f : QDir(cacheDir()).entryInfoList({"*.flxpsf"}, QDir::Files)) {
        usage.bytes += f.size();
        ++usage.lenses;
    }
    return usage;
}
int psf::clearCache() {
    std::unique_lock lock(traceMutex, std::try_to_lock);
    if (!lock.owns_lock()) return -1;
    int removed = 0;
    for (const QString &file : QDir(cacheDir()).entryList({"*.flxpsf"}, QDir::Files))
        if (QFile::remove(cacheDir() + "/" + file)) ++removed;
    for (const QString &file : QDir(cacheDir()).entryList({"*.info"}, QDir::Files))
        QFile::remove(cacheDir() + "/" + file);
    return removed;
}
void psf::setCacheLimit(qint64 bytes) {
    cacheLimit.store(std::max<qint64>(0, bytes));
    if (bytes <= 0) return;
    std::unique_lock lock(traceMutex, std::try_to_lock);
    if (lock.owns_lock()) pruneCacheLocked({});
}
QString psf::traceError(const QString &id) {
    std::lock_guard lock(errorMutex);
    return traceErrors.value(id);
}
std::shared_ptr<const PsfSlice> psf::slice(const QString &id,double aperture,double focusM,double softFocus) {
    struct Cache {
        QString id;
        Profile profile;
        double aperture=0, focus=0, soft=-1;
        std::shared_ptr<const PsfSlice> result;
    };
    thread_local Cache last;
    if (id.isEmpty()) return {};
    if (last.id!=id) {
        try {
            auto p=parse(bytesFor(id),id);
            last={id,std::move(p),0,0,-1,{}};
            noteError(id,{});
        } catch (const std::exception &error) { noteError(id,QString::fromUtf8(error.what())); return {}; }
    }
    if (!last.result || last.aperture!=aperture || last.focus!=focusM || last.soft!=softFocus) {
        last.result=sample(last.profile,aperture,focusM,softFocus);
        last.aperture=aperture; last.focus=focusM; last.soft=softFocus;
    }
    return last.result;
}
std::shared_ptr<const PsfSlice> psf::sliceOf(const QByteArray &bytes,double aperture,double focusM,double softFocus) {
    return sample(parse(bytes,QStringLiteral("check")),aperture,focusM,softFocus);
}
