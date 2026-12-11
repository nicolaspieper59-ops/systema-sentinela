#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <cctype>

static std::string enMinuscules(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool validerTousLesCorps(const std::string& cheminJson) {
    std::cout << "==================================================\n";
    std::cout << "  SYSTEMA SENTINELA — VALIDATEUR UNIFIÉ GLOBAL    \n";
    std::cout << "==================================================\n";

    std::ifstream fichier(cheminJson, std::ios::binary | std::ios::ate);
    if (!fichier.is_open()) {
        std::cerr << "[ERREUR CRITIQUE] Impossible d'ouvrir le fichier : " << cheminJson << "\n";
        return false;
    }

    std::streamsize tailleSigned = fichier.tellg();
    if (tailleSigned < 100) {
        std::cerr << "[ERREUR] Le fichier JSON est vide ou trop court (< 100 octets).\n";
        return false;
    }
    size_t tailleFichier = static_cast<size_t>(tailleSigned);

    fichier.seekg(0, std::ios::beg);
    std::ostringstream buffer;
    buffer << fichier.rdbuf();
    std::string contenu = buffer.str();
    std::string contenuLow = enMinuscules(contenu);

    if (contenu.find("\"ALMANACH\"") == std::string::npos || contenu.find("\"DATA\"") == std::string::npos) {
        std::cerr << "[ERREUR] Structure invalide : blocs ALMANACH ou DATA manquants.\n";
        return false;
    }

    const std::vector<std::string> corpsRequis = {
        "soleil", "lune", "mercure", "venus", "mars",
        "jupiter", "saturne", "uranus", "neptune"
    };

    std::cout << "[INFO] Analyse structurelle du fichier " << cheminJson << " ...\n";
    for (const auto& corps : corpsRequis) {
        std::string motif = "\"" + corps + "\"";
        if (contenuLow.find(motif) == std::string::npos) {
            std::cerr << "[ERREUR] Corps manquant dans DATA : " << corps << "\n";
            return false;
        }
    }

    std::cout << "[SUCCÈS] Fichier éphémérides vérifié (" << tailleFichier << " octets).\n";
    std::cout << "--------------------------------------------------\n";
    std::cout << "[SUCCÈS] Tous les tests structurels et de nomenclature sont validés.\n";
    return true;
}

int main(int argc, char* argv[]) {
    std::string chemin = (argc > 1) ? argv[1] : "flux_live.json";
    return validerTousLesCorps(chemin) ? 0 : 1;
}
