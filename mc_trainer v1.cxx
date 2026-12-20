#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <cmath>
#include <random>
#include <algorithm>
#include <chrono>
#include <iomanip>

// ============================================================================
// MONTE CRISTO NNUE TRAINER (100% CUSTOM C++ ARCHITECTURE: 768 -> 256 -> 1)
// ============================================================================

const int INPUT_SIZE = 768;  // 12 κομμάτια x 64 τετράγωνα
const int HIDDEN_SIZE = 256; // 256 νευρώνες στο κρυφό επίπεδο

struct TrainingSample {
    std::vector<int> active_features; // Μόνο τα ενεργά κομμάτια (έως 32) για 20x ταχύτητα!
    float target_wp;                  // Στόχος πιθανότητας νίκης [0.0 .. 1.0]
};

// Μετατροπή ενός FEN σε λίστα ενεργών features (0..767)
std::vector<int> fen_to_features(const std::string& fen) {
    std::vector<int> feats;
    feats.reserve(32);
    int rank = 7; // Ξεκινάμε από την 8η γραμμή (rank 7 -> a8=56)
    int file = 0;

    for (size_t i = 0; i < fen.size(); ++i) {
        char c = fen[i];
        if (c == ' ') break;
        if (c == '/') {
            rank--;
            file = 0;
        } else if (c >= '1' && c <= '8') {
            file += (c - '0');
        } else {
            int p_idx = -1;
            switch (c) {
                case 'P': p_idx = 0; break;
                case 'N': p_idx = 1; break;
                case 'B': p_idx = 2; break;
                case 'R': p_idx = 3; break;
                case 'Q': p_idx = 4; break;
                case 'K': p_idx = 5; break;
                case 'p': p_idx = 6; break;
                case 'n': p_idx = 7; break;
                case 'b': p_idx = 8; break;
                case 'r': p_idx = 9; break;
                case 'q': p_idx = 10; break;
                case 'k': p_idx = 11; break;
            }
            if (p_idx != -1) {
                int sq = rank * 8 + file; // A1=0 .. H8=63
                feats.push_back(p_idx * 64 + sq);
                file++;
            }
        }
    }
    return feats;
}

// Συνάρτηση Sigmoid για μετατροπή centipawns <-> πιθανότητα νίκης
inline float sigmoid(float x) {
    return 1.0f / (1.0f + std::exp(-x));
}

int main() {
    std::cout << "=== MONTE CRISTO NNUE TRAINER (C++) ===\n";
    std::cout << "Φόρτωση δεδομένων από /storage/emulated/0/mc_dataset.txt ...\n" << std::flush;

    std::ifstream in("/storage/emulated/0/mc_dataset.txt");
    if (!in.is_open()) {
        std::cout << "Σφάλμα: Δεν βρέθηκε το αρχείο mc_dataset.txt!\n";
        return 1;
    }

    std::vector<TrainingSample> dataset;
    std::string line;
    const float EVAL_SCALE = 400.0f; // Κλίμακα μετατροπής centipawns σε πιθανότητα

    while (std::getline(in, line)) {
        size_t p1 = line.find(" | ");
        if (p1 == std::string::npos) continue;
        size_t p2 = line.find(" | ", p1 + 3);
        if (p2 == std::string::npos) continue;

        std::string fen = line.substr(0, p1);
        float eval_cp = std::stof(line.substr(p1 + 3, p2 - (p1 + 3)));
        float game_res = std::stof(line.substr(p2 + 3));

        // Συνδυασμός 70% σκορ αναζήτησης + 30% τελικό αποτέλεσμα παρτίδας
        float eval_wp = sigmoid(eval_cp / EVAL_SCALE);
        float target = 0.70f * eval_wp + 0.30f * game_res;

        dataset.push_back({fen_to_features(fen), target});
    }
    in.close();

    std::cout << "Φορτώθηκαν επιτυχώς " << dataset.size() << " θέσεις εκπαίδευσης!\n";
    if (dataset.empty()) return 1;

    // Αρχικοποίηση βαρών δικτύου (Xavier/He Initialization)
    std::mt19937 rng(42);
    std::normal_distribution<float> dist_w1(0.0f, std::sqrt(2.0f / 32.0f));
    std::normal_distribution<float> dist_w2(0.0f, std::sqrt(2.0f / HIDDEN_SIZE));

    std::vector<float> W1(INPUT_SIZE * HIDDEN_SIZE);
    std::vector<float> B1(HIDDEN_SIZE, 0.0f);
    std::vector<float> W2(HIDDEN_SIZE);
    float B2 = 0.0f;

    for (auto& w : W1) w = dist_w1(rng);
    for (auto& w : W2) w = dist_w2(rng);

    // Παράμετροι Adam Optimizer
    std::vector<float> mW1(W1.size(), 0.0f), vW1(W1.size(), 0.0f);
    std::vector<float> mB1(B1.size(), 0.0f), vB1(B1.size(), 0.0f);
    std::vector<float> mW2(W2.size(), 0.0f), vW2(W2.size(), 0.0f);
    float mB2 = 0.0f, vB2 = 0.0f;

    int epochs = 25;
    std::cout << "Πόσα περάσματα (epochs) να γίνουν (προτείνεται 20-25); ";
    std::cin >> epochs;

    float lr = 0.001f;
    const float beta1 = 0.9f, beta2 = 0.999f, eps = 1e-8f;
    long long step = 0;

    std::vector<float> hidden(HIDDEN_SIZE);
    std::vector<float> grad_hidden(HIDDEN_SIZE);

    std::cout << "\nΞεκινάει η εκπαίδευση του δικού σου NNUE...\n";

    for (int ep = 1; ep <= epochs; ++ep) {
        auto ep_start = std::chrono::steady_clock::now();
        std::shuffle(dataset.begin(), dataset.end(), rng);

        double total_loss = 0.0;

        // Μείωση learning rate στο τέλος για μέγιστη ακρίβεια
        if (ep == 15) lr = 0.0003f;
        if (ep == 21) lr = 0.0001f;

        for (size_t idx = 0; idx < dataset.size(); ++idx) {
            step++;
            const auto& sample = dataset[idx];

            // 1. FORWARD PASS (Πρόβλεψη)
            for (int j = 0; j < HIDDEN_SIZE; ++j) hidden[j] = B1[j];
            for (int f : sample.active_features) {
                const float* w_row = &W1[f * HIDDEN_SIZE];
                for (int j = 0; j < HIDDEN_SIZE; ++j) {
                    hidden[j] += w_row[j];
                }
            }

            // Clipped ReLU [0, 1] + Υπολογισμός Εξόδου
            float out_raw = B2;
            for (int j = 0; j < HIDDEN_SIZE; ++j) {
                if (hidden[j] < 0.0f) hidden[j] = 0.0f;
                else if (hidden[j] > 1.0f) hidden[j] = 1.0f;
                out_raw += hidden[j] * W2[j];
            }

            float pred = sigmoid(out_raw);
            float diff = pred - sample.target_wp;
            total_loss += diff * diff;

            // 2. BACKWARD PASS (Διόρθωση λαθών - Backpropagation)
            // Παράγωγος MSE με Sigmoid: 2 * (pred - target) * pred * (1 - pred)
            float d_out = 2.0f * diff * pred * (1.0f - pred);

            float bc1 = 1.0f - std::pow(beta1, step);
            float bc2 = 1.0f - std::pow(beta2, step);

            // Ενημέρωση B2
            mB2 = beta1 * mB2 + (1.0f - beta1) * d_out;
            vB2 = beta2 * vB2 + (1.0f - beta2) * d_out * d_out;
            B2 -= lr * (mB2 / bc1) / (std::sqrt(vB2 / bc2) + eps);

            // Ενημέρωση W2 και υπολογισμός κλίσης για το κρυφό επίπεδο
            for (int j = 0; j < HIDDEN_SIZE; ++j) {
                float g_w2 = d_out * hidden[j];
                grad_hidden[j] = (hidden[j] > 0.0f && hidden[j] < 1.0f) ? (d_out * W2[j]) : 0.0f;

                mW2[j] = beta1 * mW2[j] + (1.0f - beta1) * g_w2;
                vW2[j] = beta2 * vW2[j] + (1.0f - beta2) * g_w2 * g_w2;
                W2[j] -= lr * (mW2[j] / bc1) / (std::sqrt(vW2[j] / bc2) + eps);
            }

            // Ενημέρωση B1 και μόνο των ΕΝΕΡΓΩΝ γραμμών του W1 (Sparse Update!)
            for (int j = 0; j < HIDDEN_SIZE; ++j) {
                float g = grad_hidden[j];
                if (g == 0.0f) continue;
                mB1[j] = beta1 * mB1[j] + (1.0f - beta1) * g;
                vB1[j] = beta2 * vB1[j] + (1.0f - beta2) * g * g;
                B1[j] -= lr * (mB1[j] / bc1) / (std::sqrt(vB1[j] / bc2) + eps);
            }

            for (int f : sample.active_features) {
                int base = f * HIDDEN_SIZE;
                for (int j = 0; j < HIDDEN_SIZE; ++j) {
                    float g = grad_hidden[j];
                    if (g == 0.0f) continue;
                    int w_idx = base + j;
                    mW1[w_idx] = beta1 * mW1[w_idx] + (1.0f - beta1) * g;
                    vW1[w_idx] = beta2 * vW1[w_idx] + (1.0f - beta2) * g * g;
                    W1[w_idx] -= lr * (mW1[w_idx] / bc1) / (std::sqrt(vW1[w_idx] / bc2) + eps);
                }
            }
        }

        // 3. ΑΠΟΘΗΚΕΥΣΗ ΤΟΥ ΑΡΧΕΙΟΥ ΒΑΡΩΝ ΣΕ ΚΑΘΕ EPOCH
        std::ofstream out_bin("/storage/emulated/0/montecristo_net.bin", std::ios::binary);
        if (out_bin.is_open()) {
            out_bin.write(reinterpret_cast<const char*>(W1.data()), W1.size() * sizeof(float));
            out_bin.write(reinterpret_cast<const char*>(B1.data()), B1.size() * sizeof(float));
            out_bin.write(reinterpret_cast<const char*>(W2.data()), W2.size() * sizeof(float));
            out_bin.write(reinterpret_cast<const char*>(&B2), sizeof(float));
            out_bin.close();
        }

        auto ep_end = std::chrono::steady_clock::now();
        long long ep_secs = std::chrono::duration_cast<std::chrono::seconds>(ep_end - ep_start).count();
        double mse = total_loss / dataset.size();

        std::cout << "Epoch " << std::setw(2) << ep << "/" << epochs
                  << " | Σφάλμα (MSE): " << std::fixed << std::setprecision(6) << mse
                  << " | Χρόνος: " << ep_secs << "s [Αποθηκεύτηκε!]\n" << std::flush;
    }

    std::cout << "\nΣΥΓΧΑΡΗΤΗΡΙΑ! Το δικό σου αρχείο NNUE είναι έτοιμο: /storage/emulated/0/montecristo_net.bin\n";
    return 0;
}
