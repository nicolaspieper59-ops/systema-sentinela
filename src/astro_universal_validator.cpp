#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <vector>

// Parseur JSON minimaliste suffisant pour valider objets, tableaux, chaînes et nombres.
// Pour une production exigeante, préférer nlohmann/json ou simdjson.
struct JsonVal {
    enum Type { Null, Bool, Number, String, Array, Object };
    Type type = Null;
    double num = 0.0;
    std::string str;
    std::vector<JsonVal> arr;
    std::map<std::string, JsonVal> obj;
};

class MiniJsonParser {
public:
    explicit MiniJsonParser(const std::string& src) : s_(src), pos_(0) {}

    bool parse(JsonVal& out) {
        skipWs();
        if (!parseValue(out)) return false;
        skipWs();
        return pos_ == s_.size();
    }

private:
    const std::string& s_;
    size_t pos_;

    void skipWs() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) {
            ++pos_;
        }
    }

    bool parseValue(JsonVal& v) {
        skipWs();
        if (pos_ >= s_.size()) return false;
        char c = s_[pos_];
        if (c == '{') return parseObject(v);
        if (c == '[') return parseArray(v);
        if (c == '"') {
            v.type = JsonVal::String;
            return parseString(v.str);
        }
        if (c == 't') {
            if (s_.compare(pos_, 4, "true") == 0) {
                pos_ += 4;
                v.type = JsonVal::Bool;
                v.num = 1.0;
                return true;
            }
            return false;
        }
        if (c == 'f') {
            if (s_.compare(pos_, 5, "false") == 0) {
                pos_ += 5;
                v.type = JsonVal::Bool;
                v.num = 0.0;
                return true;
            }
            return false;
        }
        if (c == 'n') {
            if (s_.compare(pos_, 4, "null") == 0) {
                pos_ += 4;
                v.type = JsonVal::Null;
                return true;
            }
            return false;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parseNumber(v);
        }
        return false;
    }

    bool parseString(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) return false;
                char esc = s_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > s_.size()) return false;
                        pos_ += 4;
                        out.push_back('?');
                        break;
                    }
                    default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseNumber(JsonVal& v) {
        size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        std::string token = s_.substr(start, pos_ - start);
        char* endPtr = nullptr;
        double val = std::strtod(token.c_str(), &endPtr);
        if (endPtr != token.c_str() + token.size() || !std::isfinite(val)) return false;
        v.type = JsonVal::Number;
        v.num = val;
        return true;
    }

    bool parseArray(JsonVal& v) {
        v.type = JsonVal::Array;
        ++pos_; // '['
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < s_.size()) {
            JsonVal elem;
            if (!parseValue(elem)) return false;
            v.arr.push_back(std::move(elem));
            skipWs();
            if (pos_ >= s_.size()) return false;
            if (s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            if (s_[pos_] != ',') return false;
            ++pos_;
        }
        return false;
    }

    bool parseObject(JsonVal& v) {
        v.type = JsonVal::Object;
        ++pos_; // '{'
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < s_.size()) {
            skipWs();
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return false;
            ++pos_;
            JsonVal val;
            if (!parseValue(val)) return false;
            v.obj[key] = std::move(val);
            skipWs();
            if (pos_ >= s_.size()) return false;
            if (s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            if (s_[pos_] != ',') return false;
            ++pos_;
        }
        return false;
    }
};

static std::string toLower(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

static const JsonVal* findKeyCaseInsensitive(const JsonVal& obj, const std::string& targetLow) {
    if (obj.type != JsonVal::Object) return nullptr;
    for (const auto& kv : obj.obj) {
        if (toLower(kv.first) == targetLow) return &kv.second;
    }
    return nullptr;
}

static bool collectFiniteNumbers(const JsonVal& v, size_t& count, size_t& nonFinite) {
    switch (v.type) {
        case JsonVal::Number:
            ++count;
            if (!std::isfinite(v.num)) ++nonFinite;
            return std::isfinite(v.num);
        case JsonVal::Array:
            for (const auto& e : v.arr) {
                if (!collectFiniteNumbers(e, count, nonFinite)) return false;
            }
            return true;
        case JsonVal::Object:
            for (const auto& kv : v.obj) {
                if (!collectFiniteNumbers(kv.second, count, nonFinite)) return false;
            }
            return true;
        default:
            return true;
    }
}

// Vérifie si un objet corps contient une fenêtre temporelle [t_min, t_max] couvrant targetEpoch (si fourni).
static bool checkTimeCoverage(const JsonVal& bodyVal, bool hasTargetEpoch, double targetEpoch) {
    if (bodyVal.type != JsonVal::Object) return false;
    double minStart = std::numeric_limits<double>::infinity();
    double maxEnd = -std::numeric_limits<double>::infinity();
    bool foundWindow = false;

    auto considerPair = [&](double a, double b) {
        if (std::isfinite(a) && std::isfinite(b)) {
            if (a > b) std::swap(a, b);
            minStart = std::min(minStart, a);
            maxEnd = std::max(maxEnd, b);
            foundWindow = true;
        }
    };

    const JsonVal* tMin = findKeyCaseInsensitive(bodyVal, "t_min");
    const JsonVal* tMax = findKeyCaseInsensitive(bodyVal, "t_max");
    if (tMin && tMin->type == JsonVal::Number && tMax && tMax->type == JsonVal::Number) {
        considerPair(tMin->num, tMax->num);
    }

    const JsonVal* segs = findKeyCaseInsensitive(bodyVal, "segments");
    if (!segs) segs = findKeyCaseInsensitive(bodyVal, "windows");
    if (segs && segs->type == JsonVal::Array) {
        for (const auto& s : segs->arr) {
            if (s.type != JsonVal::Object) continue;
            const JsonVal* s0 = findKeyCaseInsensitive(s, "t0");
            if (!s0) s0 = findKeyCaseInsensitive(s, "start");
            const JsonVal* s1 = findKeyCaseInsensitive(s, "t1");
            if (!s1) s1 = findKeyCaseInsensitive(s, "end");
            if (s0 && s0->type == JsonVal::Number && s1 && s1->type == JsonVal::Number) {
                considerPair(s0->num, s1->num);
            }
        }
    }

    if (hasTargetEpoch && foundWindow) {
        return (targetEpoch >= minStart && targetEpoch <= maxEnd);
    }
    return true;
}

// Compare des angles en degrés avec une référence JSON optionnelle :
// Format attendu de refJson : { "max_error_arcsec": 2.0, "samples": { "mars": { "ra_deg": ..., "dec_deg": ... }, ... } }
static bool validateAgainstReference(
    const JsonVal& dataObj,
    const std::string& refPath,
    double defaultMaxArcsec
) {
    if (refPath.empty()) return true;

    std::ifstream refFile(refPath);
    if (!refFile.is_open()) {
        std::cerr << "[ERREUR] Impossible d'ouvrir le fichier de référence : " << refPath << "\n";
        return false;
    }
    std::ostringstream oss;
    oss << refFile.rdbuf();
    MiniJsonParser parser(oss.str());
    JsonVal root;
    if (!parser.parse(root) || root.type != JsonVal::Object) {
        std::cerr << "[ERREUR] Fichier de référence JSON invalide : " << refPath << "\n";
        return false;
    }

    double maxAllowedArcsec = defaultMaxArcsec;
    const JsonVal* maxErrVal = findKeyCaseInsensitive(root, "max_error_arcsec");
    if (maxErrVal && maxErrVal->type == JsonVal::Number && maxErrVal->num > 0.0) {
        maxAllowedArcsec = maxErrVal->num;
    }

    const JsonVal* samples = findKeyCaseInsensitive(root, "samples");
    if (!samples || samples->type != JsonVal::Object) {
        std::cerr << "[ERREUR] Bloc 'samples' manquant dans le fichier de référence.\n";
        return false;
    }

    double worstArcsec = 0.0;
    size_t checked = 0;

    for (const auto& kv : samples->obj) {
        std::string bodyKey = toLower(kv.first);
        const JsonVal* actualBody = findKeyCaseInsensitive(dataObj, bodyKey);
        if (!actualBody || actualBody->type != JsonVal::Object || kv.second.type != JsonVal::Object) {
            std::cerr << "[ERREUR] Corps de référence introuvable ou invalide : " << bodyKey << "\n";
            return false;
        }

        // Compare les clés numériques communes se terminant par "_deg" (ex. ra_deg, dec_deg, az_deg, el_deg).
        for (const auto& mKv : kv.second.obj) {
            std::string metricLow = toLower(mKv.first);
            if (metricLow.size() >= 4 && metricLow.substr(metricLow.size() - 4) == "_deg") {
                if (mKv.second.type != JsonVal::Number || !std::isfinite(mKv.second.num)) continue;
                const JsonVal* actualMetric = findKeyCaseInsensitive(*actualBody, metricLow);
                if (!actualMetric || actualMetric->type != JsonVal::Number || !std::isfinite(actualMetric->num)) {
                    std::cerr << "[ERREUR] Métrique '" << metricLow << "' manquante ou non numérique pour " << bodyKey << "\n";
                    return false;
                }
                double diffDeg = std::abs(actualMetric->num - mKv.second.num);
                // Gestion du wrap 0/360° si le nom contient "ra" ou "az"
                if (metricLow.find("ra") != std::string::npos || metricLow.find("az") != std::string::npos) {
                    diffDeg = std::fmod(diffDeg, 360.0);
                    if (diffDeg > 180.0) diffDeg = 360.0 - diffDeg;
                }
                double diffArcsec = diffDeg * 3600.0;
                worstArcsec = std::max(worstArcsec, diffArcsec);
                ++checked;
                if (diffArcsec > maxAllowedArcsec) {
                    std::cerr << "[ÉCHEC PRÉCISION] " << bodyKey << "." << metricLow
                              << " écart = " << std::fixed << std::setprecision(4) << diffArcsec
                              << "\" (> seuil " << maxAllowedArcsec << "\")\n";
                    return false;
                }
            }
        }
    }

    std::cout << "[PRÉCISION] " << checked << " métriques comparées — écart max = "
              << std::fixed << std::setprecision(4) << worstArcsec
              << "\" (seuil <= " << maxAllowedArcsec << "\")\n";
    return true;
}

bool validerFichierEphemerides(
    const std::string& cheminJson,
    const std::string& cheminRef,
    bool hasEpoch,
    double epochVal,
    double maxArcsec
) {
    std::cout << "==========================================================\n";
    std::cout << "  SYSTEMA SENTINELA — VALIDATEUR STRUCTURE & PRÉCISION (″) \n";
    std::cout << "==========================================================\n";

    std::ifstream fichier(cheminJson, std::ios::binary | std::ios::ate);
    if (!fichier.is_open()) {
        std::cerr << "[ERREUR CRITIQUE] Impossible d'ouvrir : " << cheminJson << "\n";
        return false;
    }

    std::streamsize tailleSigned = fichier.tellg();
    if (tailleSigned < 100) {
        std::cerr << "[ERREUR] Fichier vide ou trop court (< 100 octets).\n";
        return false;
    }
    size_t tailleFichier = static_cast<size_t>(tailleSigned);

    fichier.seekg(0, std::ios::beg);
    std::ostringstream buffer;
    buffer << fichier.rdbuf();

    MiniJsonParser parser(buffer.str());
    JsonVal root;
    if (!parser.parse(root) || root.type != JsonVal::Object) {
        std::cerr << "[ERREUR] JSON mal formé à la racine.\n";
        return false;
    }

    const JsonVal* almanach = findKeyCaseInsensitive(root, "almanach");
    const JsonVal* data = findKeyCaseInsensitive(root, "data");
    if (!almanach || !data || data->type != JsonVal::Object) {
        std::cerr << "[ERREUR] Blocs 'ALMANACH' ou 'DATA' (objet) manquants.\n";
        return false;
    }

    const std::vector<std::string> corpsRequis = {
        "soleil", "lune", "mercure", "venus", "mars",
        "jupiter", "saturne", "uranus", "neptune"
    };

    for (const auto& corps : corpsRequis) {
        const JsonVal* bodyVal = findKeyCaseInsensitive(*data, corps);
        if (!bodyVal) {
            std::cerr << "[ERREUR] Corps manquant dans DATA : " << corps << "\n";
            return false;
        }
        if (!checkTimeCoverage(*bodyVal, hasEpoch, epochVal)) {
            std::cerr << "[ERREUR] Fenêtre temporelle hors bornes pour " << corps
                      << " (époque cible = " << epochVal << ")\n";
            return false;
        }
    }

    size_t numCount = 0;
    size_t nonFiniteCount = 0;
    if (!collectFiniteNumbers(*data, numCount, nonFiniteCount) || nonFiniteCount > 0) {
        std::cerr << "[ERREUR] Valeurs numériques non finies détectées dans DATA (" << nonFiniteCount << ").\n";
        return false;
    }

    std::cout << "[SUCCÈS] JSON valide (" << tailleFichier << " octets, "
              << numCount << " nombres finis, 9 corps présents dans DATA).\n";

    if (!validateAgainstReference(*data, cheminRef, maxArcsec)) {
        return false;
    }

    std::cout << "----------------------------------------------------------\n";
    std::cout << "[SUCCÈS] Validation globale réussie.\n";
    return true;
}

int main(int argc, char* argv[]) {
    std::string cheminJson = "flux_live.json";
    std::string cheminRef;
    bool hasEpoch = false;
    double epochVal = 0.0;
    double maxArcsec = 2.0;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--ref" && i + 1 < argc) {
            cheminRef = argv[++i];
        } else if (arg == "--epoch" && i + 1 < argc) {
            char* endPtr = nullptr;
            epochVal = std::strtod(argv[++i], &endPtr);
            hasEpoch = (endPtr != nullptr && *endPtr == '\0' && std::isfinite(epochVal));
        } else if (arg == "--max-arcsec" && i + 1 < argc) {
            char* endPtr = nullptr;
            double v = std::strtod(argv[++i], &endPtr);
            if (endPtr != nullptr && *endPtr == '\0' && std::isfinite(v) && v > 0.0) {
                maxArcsec = v;
            }
        } else if (arg[0] != '-') {
            cheminJson = arg;
        }
    }

    return validerFichierEphemerides(cheminJson, cheminRef, hasEpoch, epochVal, maxArcsec) ? 0 : 1;
}
