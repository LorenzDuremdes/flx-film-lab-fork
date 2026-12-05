#include "PsfAtlas.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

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
Profile parse(const QByteArray &bytes, const QString &id) {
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
    require(QStringList{"measured","patent-simulation","generic-design","artistic"}.contains(p.info.category),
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
    p.info.focusMin=p.focus.front(); p.info.focusMax=p.focus.back();
    p.info.defaultPupilShading = o.value("defaultPupilShading").toDouble(0);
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
    return result;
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
    std::vector<PsfInfo> result;
    for (QString dir : {QString(":/lens-profiles"),userDir()}) {
        for (const QString &file : QDir(dir).entryList({"*.flxpsf"},QDir::Files,QDir::Name)) {
            const QString stem=file.chopped(7);
            const QString id=dir.startsWith(':')?"builtin:"+stem:stem;
            try {
                auto bytes=readFile(pathFor(id));
                if (!id.startsWith("builtin:") && digest(bytes)!=id) continue;
                result.push_back(parse(bytes,id).info);
            } catch (const std::exception &) { continue; }
        }
    }
    if (isLegacy(currentLegacy))
        result.push_back(parse(readFile(pathFor(currentLegacy)), currentLegacy).info);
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
            auto bytes=readFile(pathFor(id));
            if (!id.startsWith("builtin:") && digest(bytes)!=id) return {};
            auto p=parse(bytes,id);
            last={id,std::move(p),0,0,-1,{}};
        } catch (const std::runtime_error &) { return {}; }
    }
    if (!last.result || last.aperture!=aperture || last.focus!=focusM || last.soft!=softFocus) {
        last.result=sample(last.profile,aperture,focusM,softFocus);
        last.aperture=aperture; last.focus=focusM; last.soft=softFocus;
    }
    return last.result;
}
