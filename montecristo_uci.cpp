#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <map>
#include <chrono>
#include <memory>
#include <algorithm>
#include <thread>
#include <atomic>
#include <queue>
#include <mutex>
#include "/storage/emulated/0/chess.hpp"
#include <random>

// Νέο, ελαφρύ entry αποκλειστικά για την ταχύτητα του Gameplay
struct MainTTEntry {
    uint64_t hash;         // Για να είμαστε σίγουροι ότι δεν έχουμε collision
    int depth;             // Το βάθος της ανάλυσης
    int score;             // Το σκορ της θέσης
    int flag;              // 0 = EXACT, 1 = ALPHA (Upper Bound), 2 = BETA (Lower Bound)
    chess::Move best_move; // Η καλύτερη κίνηση που βρέθηκε σε αυτή τη θέση
    bool valid;            // Αν η θέση είναι έγκυρη
};

// 4x ΜΕΓΑΛΥΤΕΡΟΣ ΠΙΝΑΚΑΣ: 4.194.304 στοιχεία (~128 MB RAM - 100% ασφαλές για Android/Termux)
const int TT_SIZE = 1 << 22; 
std::vector<MainTTEntry> main_tt_table(TT_SIZE);

int tt_clear_counter = 0;

// Δεν σβήνουμε τον πίνακα σε κάθε κίνηση! Κρατάμε τη μνήμη της προηγούμενης σκέψης
// και τον καθαρίζουμε μόνο κάθε 6 κινήσεις ώστε να μη γεμίζει με άχρηστες θέσεις.
void clear_main_tt() {
    tt_clear_counter++;
    if (tt_clear_counter >= 6) {
        tt_clear_counter = 0;
        for (int i = 0; i < TT_SIZE; i++) {
            main_tt_table[i].valid = false;
            main_tt_table[i].hash = 0;
        }
    }
}


// Μέγιστες διαστάσεις για τον πίνακα LMR (καλύπτει βάθος έως 64 και 64 κινήσεις)
int LMR_TABLE[64][64];

// Συνάρτηση που υπολογίζει τον πίνακα ΜΙΑ φορά κατά την εκκίνηση της engine
void init_lmr_table() {
    for (int depth = 0; depth < 64; depth++) {
        for (int moves = 0; moves < 64; moves++) {
            if (depth == 0 || moves == 0) {
                LMR_TABLE[depth][moves] = 0;
            } else {
                // Κλασικός, δοκιμασμένος μαθηματικός τύπος για LMR (τύπου Stockfish/Ethereal)
                double r = 0.5 + log(depth) * log(moves) / 2.25;
                LMR_TABLE[depth][moves] = (int)r;
            }
        }
    }
}

std::atomic<bool> ai_interrupt_flag(false);
std::chrono::time_point<std::chrono::steady_clock> start_time;
int MAX_SEARCH_TIME_MS = 0;

// Ορισμός της εξαίρεσης για τη διακοπή της αναζήτησης λόγω χρόνου
class SearchInterruptException : public std::exception {
public:
    const char* what() const noexcept override {
        return "Search interrupted by time limit.";
    }
};

using namespace chess;
using namespace std;

// --- Δομές Δεδομένων για το Δέντρο Λύσης ---
struct Node {
    Move move;
    std::vector<std::shared_ptr<Node>> children; 
};
using TreePtr = std::shared_ptr<Node>;
using Tree = std::vector<TreePtr>;

// --- Global counters / structures ---
const std::string fen_file = "fen_list_labeled.txt";
uint64_t NODES = 0;
Color ROOT_SIDE = Color::WHITE;

const int INF = 1000000;
const int MATE_VALUE = 900000;

// =========================================================================
// ΚΛΑΣΙΚΟΙ ΠΙΝΑΚΕΣ (SIMPLIFIED EVALUATION - TOMASZ MICHNIEWSKI)
// Προσαρμοσμένοι για A1 = 0 (1η γραμμή πάνω-πάνω, 8η γραμμή κάτω-κάτω)
// =========================================================================

// 1. ΠΙΟΝΙΑ (PAWNS)
const int pawn_pst[64] = {
      0,   0,   0,   0,   0,   0,   0,   0, // 1η γραμμή
      5,  10,  10, -20, -20,  10,  10,   5, // 2η γραμμή (ποινή σε d2, e2 για να ανοίγει το κέντρο)
      5,  -5, -10,   0,   0, -10,  -5,   5, // 3η γραμμή
      0,   0,   0,  20,  20,   0,   0,   0, // 4η γραμμή (μπόνους σε d4, e4)
      5,   5,  10,  25,  25,  10,   5,   5, // 5η γραμμή (μπόνους σε d5, e5)
     10,  10,  20,  30,  30,  20,  10,  10, // 6η γραμμή
     50,  50,  50,  50,  50,  50,  50,  50, // 7η γραμμή (κοντά στην προαγωγή)
      0,   0,   0,   0,   0,   0,   0,   0  // 8η γραμμή
};

// Στο Endgame τα πιόνια παίρνουν παραπάνω αξία όσο προχωρούν
const int pawn_endgame_pst[64] = {
      0,   0,   0,   0,   0,   0,   0,   0,
     10,  10,  10,  10,  10,  10,  10,  10,
     10,  10,  10,  10,  10,  10,  10,  10,
     20,  20,  20,  20,  20,  20,  20,  20,
     30,  30,  30,  30,  30,  30,  30,  30,
     50,  50,  50,  50,  50,  50,  50,  50,
     80,  80,  80,  80,  80,  80,  80,  80,
      0,   0,   0,   0,   0,   0,   0,   0
};

// 2. ΙΠΠΟΙ (KNIGHTS)
const int knight_pst[64] = {
    -50, -40, -30, -30, -30, -30, -40, -50, // 1η γραμμή (βγες από την πίσω γραμμή)
    -40, -20,   0,   5,   5,   0, -20, -40, // 2η γραμμή
    -30,   5,  10,  15,  15,  10,   5, -30, // 3η γραμμή (c3, f3 = +10)
    -30,   0,  15,  20,  20,  15,   0, -30, // 4η γραμμή (κέντρο = +20)
    -30,   5,  15,  20,  20,  15,   5, -30, // 5η γραμμή
    -30,   0,  10,  15,  15,  10,   0, -30, // 6η γραμμή
    -40, -20,   0,   0,   0,   0, -20, -40, // 7η γραμμή
    -50, -40, -30, -30, -30, -30, -40, -50  // 8η γραμμή
};

const int knight_endgame_pst[64] = {
    -50, -40, -30, -30, -30, -30, -40, -50,
    -40, -20,   0,   0,   0,   0, -20, -40,
    -30,   0,  10,  15,  15,  10,   0, -30,
    -30,   5,  15,  20,  20,  15,   5, -30,
    -30,   0,  15,  20,  20,  15,   0, -30,
    -30,   5,  10,  15,  15,  10,   5, -30,
    -40, -20,   0,   5,   5,   0, -20, -40,
    -50, -40, -30, -30, -30, -30, -40, -50
};

// 3. ΑΞΙΩΜΑΤΙΚΟΙ (BISHOPS)
const int bishop_pst[64] = {
    -20, -10, -10, -10, -10, -10, -10, -20, // 1η γραμμή
    -10,   5,   0,   0,   0,   0,   5, -10, // 2η γραμμή (b2, g2 = +5 για φιανκέτο)
    -10,  10,  10,  10,  10,  10,  10, -10, // 3η γραμμή
    -10,   0,  10,  10,  10,  10,   0, -10, // 4η γραμμή
    -10,   5,   5,  10,  10,   5,   5, -10, // 5η γραμμή
    -10,   0,   5,  10,  10,   5,   0, -10, // 6η γραμμή
    -10,   0,   0,   0,   0,   0,   0, -10, // 7η γραμμή
    -20, -10, -10, -10, -10, -10, -10, -20  // 8η γραμμή
};

const int bishop_endgame_pst[64] = {
    -20, -10, -10, -10, -10, -10, -10, -20,
    -10,   0,   0,   0,   0,   0,   0, -10,
    -10,   0,   5,  10,  10,   5,   0, -10,
    -10,   5,   5,  10,  10,   5,   5, -10,
    -10,   0,  10,  10,  10,  10,   0, -10,
    -10,  10,  10,  10,  10,  10,  10, -10,
    -10,   5,   0,   0,   0,   0,   5, -10,
    -20, -10, -10, -10, -10, -10, -10, -20
};

// 4. ΠΥΡΓΟΙ (ROOKS)
const int rook_pst[64] = {
      0,   0,   0,   5,   5,   0,   0,   0, // 1η γραμμή (d1, e1 = +5)
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
      5,  10,  10,  10,  10,  10,  10,   5, // 7η γραμμή (κυριαρχία στην 7η)
      0,   0,   0,   0,   0,   0,   0,   0  // 8η γραμμή
};

const int rook_endgame_pst[64] = {
      0,   0,   0,   5,   5,   0,   0,   0,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
      5,  10,  10,  10,  10,  10,  10,   5,
      0,   0,   0,   0,   0,   0,   0,   0
};

// 5. ΒΑΣΙΛΙΣΣΑ (QUEEN)
const int queen_pst[64] = {
    -20, -10, -10,  -5,  -5, -10, -10, -20, // 1η γραμμή
    -10,   0,   5,   0,   0,   0,   0, -10, // 2η γραμμή (c2 = +5)
    -10,   5,   5,   5,   5,   5,   0, -10, // 3η γραμμή
      0,   0,   5,   5,   5,   5,   0,  -5, // 4η γραμμή
     -5,   0,   5,   5,   5,   5,   0,  -5, // 5η γραμμή
    -10,   0,   5,   5,   5,   5,   0, -10, // 6η γραμμή
    -10,   0,   0,   0,   0,   0,   0, -10, // 7η γραμμή
    -20, -10, -10,  -5,  -5, -10, -10, -20  // 8η γραμμή
};

const int queen_endgame_pst[64] = {
    -20, -10, -10,  -5,  -5, -10, -10, -20,
    -10,   0,   0,   0,   0,   0,   0, -10,
    -10,   0,   5,   5,   5,   5,   0, -10,
     -5,   0,   5,   5,   5,   5,   0,  -5,
      0,   0,   5,   5,   5,   5,   0,  -5,
    -10,   5,   5,   5,   5,   5,   0, -10,
    -10,   0,   5,   0,   0,   0,   0, -10,
    -20, -10, -10,  -5,  -5, -10, -10, -20
};

// 6. ΒΑΣΙΛΙΑΣ (KING)
const int king_middle_pst[64] = {
     20,  30,  10,   0,   0,  10,  30,  20, // 1η γραμμή (g1/b1 = +30, c1/f1 = +10)
     20,  20,   0,   0,   0,   0,  20,  20, // 2η γραμμή
    -10, -20, -20, -20, -20, -20, -20, -10, // 3η γραμμή
    -20, -30, -30, -40, -40, -30, -30, -20, // 4η γραμμή
    -30, -40, -40, -50, -50, -40, -40, -30, // 5η γραμμή
    -30, -40, -40, -50, -50, -40, -40, -30, // 6η γραμμή
    -30, -40, -40, -50, -50, -40, -40, -30, // 7η γραμμή
    -30, -40, -40, -50, -50, -40, -40, -30  // 8η γραμμή
};

// ΔΙΟΡΘΩΜΕΝΟΣ ΕΠΙΘΕΤΙΚΟΣ ΒΑΣΙΛΙΑΣ ENDGAME
const int king_endgame_pst[64] = {
    -60, -45, -35, -30, -30, -35, -45, -60, // 1η γραμμή (ισχυρή ποινή αν μείνει πίσω)
    -40, -15,   5,  10,  10,   5, -15, -40, // 2η γραμμή (βγαίνει αμέσως)
    -25,  10,  35,  45,  45,  35,  10, -25, // 3η γραμμή
    -15,  20,  50,  65,  65,  50,  20, -15, // 4η γραμμή (κέντρο = +65)
    -15,  25,  55,  75,  75,  55,  25, -15, // 5η γραμμή (πιο επιθετικό κέντρο = +75!)
    -20,  15,  40,  55,  55,  40,  15, -20, // 6η γραμμή (υποστήριξη προαγωγής)
    -35, -10,  10,  15,  15,  10, -10, -35, // 7η γραμμή
    -50, -35, -25, -20, -20, -25, -35, -50  // 8η γραμμή
};


// --- KING SAFETY TABLE (Stockfish / Glaurung style) ---
static const int SafetyTable[100] = {
   0,   0,   0,   1,   1,   2,   3,   4,   5,   6,
   8,  10,  13,  16,  20,  25,  30,  36,  42,  48,
  55,  62,  70,  80,  90, 100, 110, 120, 130, 140,
 150, 160, 170, 180, 190, 200, 210, 220, 230, 240,
 250, 260, 270, 280, 290, 300, 310, 320, 330, 340,
 350, 360, 370, 380, 390, 400, 410, 420, 430, 440,
 450, 460, 470, 480, 490, 500, 510, 520, 530, 540,
 550, 560, 570, 580, 590, 600, 610, 620, 630, 640,
 650, 650, 650, 650, 650, 650, 650, 650, 650, 650,
 650, 650, 650, 650, 650, 650, 650, 650, 650, 650
};
// Transposition Table (TT) entry
struct TTEntry {
    int depth;
    bool ok;
    Tree tree;
    string best_move_uci;
    int score;
    int flag; 
};

struct TTKey {
    uint64_t hash;
    int depth;
    Color turn;

    bool operator==(const TTKey& other) const {
        return hash == other.hash && depth == other.depth && turn == other.turn;
    }
};

struct TTKeyHash {
    size_t operator()(const TTKey& k) const {
        return k.hash ^ (k.depth << 1) ^ (static_cast<int>(k.turn) << 2);
    }
};

unordered_map<TTKey, TTEntry, TTKeyHash> TT;
// Κρατάμε έως 2 killer κινήσεις ανά βάθος (ply) χρησιμοποιώντας το raw 16-bit integer της κίνησης
uint16_t KILLERS[64][2] = {{0}};

// Πίνακας Ιστορικού: 64 τετράγωνα εκκίνησης x 64 τετράγωνα προορισμού
int HISTORY[64][64] = {{0}};



// --- FEN File Management ---
void save_fen(const string& fen, const string& description) {
    ofstream f(fen_file, ios::app);
    if (f.is_open()) {
        f << description << " --- " << fen << "\n";
        cout << "Το FEN αποθηκεύτηκε με περιγραφή.\n";
    }
}

vector<string> list_fens() {
    vector<string> fens;
    ifstream f(fen_file);
    string line;
    while (getline(f, line)) {
        if (line.find(" --- ") != string::npos) {
            fens.push_back(line);
        }
    }
    return fens;
}

void show_fens(const vector<string>& fens) {
    for (size_t i = 0; i < fens.size(); ++i) {
        size_t pos = fens[i].find(" --- ");
        string desc = fens[i].substr(0, pos);
        cout << i + 1 << ". " << desc << "\n";
    }
}

pair<string, string> select_fen_or_new() {
    auto fens = list_fens();
    if (fens.empty()) {
        cout << "Δεν υπάρχουν αποθηκευμένα FEN.\n";
        string fen, desc;
        cout << "Δώσε νέο FEN:\n";
        cin.ignore();
        getline(cin, fen);
        cout << "Δώσε περιγραφή (π.χ. 'Ματ σε 2'): ";
        getline(cin, desc);
        save_fen(fen, desc);
        return make_pair(fen, desc);
    } else {
        cout << "Διαθέσιμες θέσεις:\n";
        show_fens(fens);
        cout << "0. Δώσε νέο FEN\n";
        cout << "Διάλεξε αριθμό FEN: ";
        int choice;
        if (!(cin >> choice)) return make_pair("", "");
        cin.ignore();
        if (choice == 0) {
            string fen, desc;
            cout << "Δώσε νέο FEN:\n";
            getline(cin, fen);
            cout << "Δώσε περιγραφή (π.χ. 'Ματ σε 2'): ";
            getline(cin, desc);
            save_fen(fen, desc);
            return make_pair(fen, desc);
        } else if (choice >= 1 && choice <= (int)fens.size()) {
            size_t pos = fens[choice - 1].find(" --- ");
            string desc = fens[choice - 1].substr(0, pos);
            string fen = fens[choice - 1].substr(pos + 5);
            return make_pair(fen, desc);
        }
    }
    return make_pair("", "");
}
// --- Συνάρτηση Αξιολόγησης (Evaluation) ---
// --- Υπολογισμός Φάσης Παιχνιδιού (Game Phase) ---
// Επιστρέφει 24 στην αρχή του παιχνιδιού και μειώνεται όσο χάνονται κομμάτια
int calculate_game_phase(const Board& board) {
    int phase = 0;
    
    for (int sq = 0; sq < 64; ++sq) {
        Piece p = board.at(Square(sq));
        if (p == Piece::NONE) continue;
        
        // Προσθέτουμε βάρος ανάλογα με τα κομμάτια που είναι ζωντανά
        if (p.type() == PieceType::KNIGHT)  phase += 1;
        else if (p.type() == PieceType::BISHOP) phase += 1;
        else if (p.type() == PieceType::ROOK)   phase += 2;
        else if (p.type() == PieceType::QUEEN)  phase += 4;
    }
    
    return phase;
}

// --- Κύρια Συνάρτηση Αξιολόγησης Σκακιέρας (Evaluation) ---
// Βοηθητική συνάρτηση που ελέγχει αν η θέση είναι αυτόματη ισοπαλία λόγω υλικού
bool is_insufficient_material(const Board& board) {
    // Αν υπάρχει έστω και ένα πιόνι, πύργος ή βασίλισσα, το ματ είναι εφικτό
    if (board.pieces(chess::PieceType::PAWN).count() > 0 ||
        board.pieces(chess::PieceType::ROOK).count() > 0 ||
        board.pieces(chess::PieceType::QUEEN).count() > 0) {
        return false;
    }

    int w_knights = board.pieces(chess::PieceType::KNIGHT, chess::Color::WHITE).count();
    int b_knights = board.pieces(chess::PieceType::KNIGHT, chess::Color::BLACK).count();
    int w_bishops = board.pieces(chess::PieceType::BISHOP, chess::Color::WHITE).count();
    int b_bishops = board.pieces(chess::PieceType::BISHOP, chess::Color::BLACK).count();

    int total_minors = w_knights + b_knights + w_bishops + b_bishops;

    // 1. Βασιλιάς εναντίον Βασιλιά (K vs K)
    if (total_minors == 0) return true;

    // 2. Ένας μόνο Αξιωματικός ή ένας μόνο Ίππος στη σκακιέρα (KB vs K ή KN vs K)
    if (total_minors == 1) return true;

    // 3. Ένας Αξιωματικός για τον καθένα (KB vs KB)
    if (total_minors == 2 && w_bishops == 1 && b_bishops == 1) {
        // Έλεγχος αν οι αξιωματικοί βρίσκονται σε ίδιου χρώματος τετράγωνα
        constexpr uint64_t dark_squares_mask = 0xAA55AA55AA55AA55ULL;
        chess::Bitboard dark_squares(dark_squares_mask);

        chess::Bitboard white_bishop_bb = board.pieces(chess::PieceType::BISHOP, chess::Color::WHITE);
        chess::Bitboard black_bishop_bb = board.pieces(chess::PieceType::BISHOP, chess::Color::BLACK);

        bool white_bishop_is_dark = (white_bishop_bb & dark_squares) ? true : false;
        bool black_bishop_is_dark = (black_bishop_bb & dark_squares) ? true : false;

        // Αν είναι και οι δύο σε μαύρα ή και οι δύο σε λευκά τετράγωνα -> Ισοπαλία!
        if (white_bishop_is_dark == black_bishop_is_dark) {
            return true;
        }
    }

    return false;
}

// ============================================================================
// MONTE CRISTO CUSTOM NNUE ENGINE (INT16 + BITBOARDS - DROP-IN REPLACEMENT)
// ============================================================================
struct MonteCristoNNUE {
    static const int INPUT_SIZE = 768;
    static const int HIDDEN_SIZE = 256;
    static const int QA = 128;
    static const int QB = 128;

    alignas(32) int16_t W1[INPUT_SIZE * HIDDEN_SIZE];
    alignas(32) int16_t B1[HIDDEN_SIZE];
    alignas(32) int16_t W2[HIDDEN_SIZE];
    int32_t B2 = 0;
    bool loaded = false;

    bool load(const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in.is_open()) return false;

        float fW1[INPUT_SIZE * HIDDEN_SIZE];
        float fB1[HIDDEN_SIZE];
        float fW2[HIDDEN_SIZE];
        float fB2 = 0.0f;

        in.read(reinterpret_cast<char*>(fW1), sizeof(fW1));
        in.read(reinterpret_cast<char*>(fB1), sizeof(fB1));
        in.read(reinterpret_cast<char*>(fW2), sizeof(fW2));
        in.read(reinterpret_cast<char*>(&fB2), sizeof(fB2));

        if (!in.good()) return false;

        for (int i = 0; i < INPUT_SIZE * HIDDEN_SIZE; ++i)
            W1[i] = static_cast<int16_t>(std::round(fW1[i] * QA));
        for (int j = 0; j < HIDDEN_SIZE; ++j) {
            B1[j] = static_cast<int16_t>(std::round(fB1[j] * QA));
            W2[j] = static_cast<int16_t>(std::round(fW2[j] * QB));
        }
        B2 = static_cast<int32_t>(std::round(fB2 * QA * QB));

        loaded = true;
        return true;
    }

    int evaluate(const chess::Board& board) const {
        alignas(32) int16_t hidden[HIDDEN_SIZE];
        std::memcpy(hidden, B1, sizeof(B1));

        // Σαρώνουμε μόνο τα κατειλημμένα τετράγωνα (Bitboards)
        uint64_t occ = board.occ().getBits();
        while (occ) {
            int sq = __builtin_ctzll(occ);
            occ &= occ - 1;

            chess::Piece p = board.at(chess::Square(sq));
            int p_idx = static_cast<int>(p.type());
            if (p.color() == chess::Color::BLACK) p_idx += 6;

            int feat = p_idx * 64 + sq;
            const int16_t* w_row = &W1[feat * HIDDEN_SIZE];
            for (int j = 0; j < HIDDEN_SIZE; ++j) {
                hidden[j] += w_row[j];
            }
        }

        // Clipped ReLU [0, QA] + Επίπεδο Εξόδου
        int32_t sum = B2;
        for (int j = 0; j < HIDDEN_SIZE; ++j) {
            int16_t v = hidden[j];
            if (v < 0) v = 0;
            else if (v > QA) v = QA;
            sum += static_cast<int32_t>(v) * W2[j];
        }

        // Διορθωμένη κλίμακα σκορ (290.0f αντί 400.0f)
        float out_raw = static_cast<float>(sum) / (QA * QB);
        int white_cp = static_cast<int>(out_raw * 290.0f);
        return (board.sideToMove() == chess::Color::WHITE) ? white_cp : -white_cp;
    }
};

MonteCristoNNUE mc_nnue;
bool USE_MC_NNUE = true; // Διακόπτης: true = Δικό μας NNUE, false = Παλιό HCE


int evaluate_board(const chess::Board& board, chess::Color must_win_color = chess::Color::NONE) {
    // =========================================================================
    // ΠΡΩΤΟΣ ΕΛΕΓΧΟΣ: ΑΥΤΟΜΑΤΗ ΙΣΟΠΑΛΙΑ ΛΟΓΩ ΥΛΙΚΟΥ
    // =========================================================================
    if (is_insufficient_material(board)) {
        // ΑΝ ΠΡΕΠΕΙ ΝΑ ΚΕΡΔΙΣΟΥΜΕ, Η ΙΣΟΠΑΛΙΑ ΕΙΝΑΙ ΗΤΤΑ!
        // Τιμωρούμε την ισοπαλία με βάση το ποιος καίγεται για νίκη
        if (must_win_color == chess::Color::WHITE) return -9999; // Καταστροφή για το Λευκό
        if (must_win_color == chess::Color::BLACK) return 9999;  // Καταστροφή για το Μαύρο
        return 0; // Κανονική ισοπαλία
    }

if (USE_MC_NNUE && mc_nnue.loaded) {
    return mc_nnue.evaluate(board);
}


    // =========================================================================
    // ⚡ ΝΕΟ: TAPERED EVALUATION (ΣΤΑΔΙΑΚΗ ΑΞΙΟΛΟΓΗΣΗ - ΠΡΟΤΥΠΑ 2026)
    // =========================================================================
    int mg_score = 0; // Σκορ για το Middlegame
    int eg_score = 0; // Σκορ για το Endgame
    
    int white_pawns_in_file[8] = {0}; // 💥 Διορθώθηκε με το μέγεθος [8]
    int black_pawns_in_file[8] = {0}; // 💥 Διορθώθηκε με το μέγεθος [8]
    
    // 1. ΥΠΟΛΟΓΙΣΜΟΣ ΦΑΣΗΣ ΠΑΙΧΝΙΔΙΟΥ (GAME PHASE)
    int phase = 0;
    phase += board.pieces(chess::PieceType::KNIGHT, chess::Color::WHITE).count() * 1;
    phase += board.pieces(chess::PieceType::KNIGHT, chess::Color::BLACK).count() * 1;
    phase += board.pieces(chess::PieceType::BISHOP, chess::Color::WHITE).count() * 1;
    phase += board.pieces(chess::PieceType::BISHOP, chess::Color::BLACK).count() * 1;
    phase += board.pieces(chess::PieceType::ROOK,   chess::Color::WHITE).count() * 2;
    phase += board.pieces(chess::PieceType::ROOK,   chess::Color::BLACK).count() * 2;
    phase += board.pieces(chess::PieceType::QUEEN,  chess::Color::WHITE).count() * 4;
    phase += board.pieces(chess::PieceType::QUEEN,  chess::Color::BLACK).count() * 4;
    if (phase > 24) phase = 24; // Ασφάλεια για την περίπτωση προαγωγών

    // 2. ΥΛΙΚΗ ΑΞΙΑ ΚΑΙ ΠΙΝΑΚΕΣ ΘΕΣΗΣ (PST) ΜΕ TAPERED ΜΙΞΗ
    for (int sq = 0; sq < 64; ++sq) {
        chess::Piece p = board.at(chess::Square(sq));
        if (p == chess::Piece::NONE) continue;
        
        int p_val = 0;
        const int* mg_pst = nullptr;
        const int* eg_pst = nullptr;
        
        if (p.type() == chess::PieceType::PAWN) {
            if (p.color() == chess::Color::WHITE) white_pawns_in_file[sq % 8]++;
            else black_pawns_in_file[sq % 8]++;
        }
        
        if (p.type() == chess::PieceType::PAWN)         { p_val = 100;   mg_pst = pawn_pst;        eg_pst = pawn_endgame_pst; }
        else if (p.type() == chess::PieceType::KNIGHT)  { p_val = 320;   mg_pst = knight_pst;      eg_pst = knight_endgame_pst; }
        else if (p.type() == chess::PieceType::BISHOP)  { p_val = 330;   mg_pst = bishop_pst;      eg_pst = bishop_endgame_pst; }
        else if (p.type() == chess::PieceType::ROOK)    { p_val = 500;   mg_pst = rook_pst;        eg_pst = rook_endgame_pst; }
        else if (p.type() == chess::PieceType::QUEEN)   { p_val = 900;   mg_pst = queen_pst;       eg_pst = queen_endgame_pst; }
        else if (p.type() == chess::PieceType::KING)    { p_val = 20000; mg_pst = king_middle_pst;  eg_pst = king_endgame_pst; }
        
        int sq_idx = (p.color() == chess::Color::WHITE) ? sq : (sq ^ 56);
        
        // Υπολογισμός Middlegame και Endgame σκορ
        int mg_piece_total = p_val + ((mg_pst != nullptr) ? mg_pst[sq_idx] : 0);
        int eg_piece_total = p_val + ((eg_pst != nullptr) ? eg_pst[sq_idx] : 0);
        
        if (p.color() == chess::Color::WHITE) {
            mg_score += mg_piece_total;
            eg_score += eg_piece_total;
        } else {
            mg_score -= mg_piece_total;
            eg_score -= eg_piece_total;
        }
    }

    // 3. ΓΡΑΜΜΙΚΗ ΜΙΞΗ (TAPERED EVALUATION SCORE)
    int score = ((mg_score * phase) + (eg_score * (24 - phase))) / 24;

    // 4. ΟΡΙΣΜΟΣ ΤΗΣ IS_ENDGAME ΓΙΑ ΤΑ ΕΠΟΜΕΝΑ IF ΤΟΥ ΚΩΔΙΚΑ ΣΑΣ
    bool is_endgame = (phase <= 6);

    // =========================================================================
    // ΑΠΟ ΕΔΩ ΚΑΙ ΚΑΤΩ ΣΥΝΕΧΙΖΕΙ Ο ΥΠΟΛΟΙΠΟΣ ΚΩΔΙΚΑΣ ΣΑΣ ΩΣ ΕΧΕΙ
    // (2. Ποινές για Διπλωμένα Πιόνια, Κινητικότητα, King Safety κλπ.)
    // =========================================================================


    // 2. Ποινές για Διπλωμένα Πιόνια
    for (int file = 0; file < 8; ++file) {
        if (white_pawns_in_file[file] > 1) score -= (white_pawns_in_file[file] - 1) * 30;
        if (black_pawns_in_file[file] > 1) score += (black_pawns_in_file[file] - 1) * 30;
    }    

    // 3. Κινητικότητα Κομματιών (Mobility)
    int white_mobility = 0, black_mobility = 0;
    chess::Bitboard white_filter = ~board.us(chess::Color::WHITE);
    chess::Bitboard black_filter = ~board.us(chess::Color::BLACK);
    chess::Bitboard occ = board.occ();

    // --- ΛΕΥΚΑ ΚΟΜΜΑΤΙΑ ---
    chess::Bitboard w_knights_bb = board.pieces(chess::PieceType::KNIGHT, chess::Color::WHITE);
    while (w_knights_bb) {
        chess::Bitboard att = chess::attacks::knight(w_knights_bb.pop());
        white_mobility += (att & white_filter).count();
    }
    chess::Bitboard w_bishops_bb = board.pieces(chess::PieceType::BISHOP, chess::Color::WHITE);
    while (w_bishops_bb) {
        chess::Bitboard att = chess::attacks::bishop(w_bishops_bb.pop(), occ);
        white_mobility += (att & white_filter).count();
    }
    chess::Bitboard w_rooks_bb = board.pieces(chess::PieceType::ROOK, chess::Color::WHITE);
    while (w_rooks_bb) {
        chess::Bitboard att = chess::attacks::rook(w_rooks_bb.pop(), occ);
        white_mobility += (att & white_filter).count();
    }
    chess::Bitboard w_queens_bb = board.pieces(chess::PieceType::QUEEN, chess::Color::WHITE);
    while (w_queens_bb) {
        chess::Bitboard att = chess::attacks::queen(w_queens_bb.pop(), occ);
        white_mobility += (att & white_filter).count();
    }

    // --- ΜΑΥΡΑ ΚΟΜΜΑΤΙΑ ---
    chess::Bitboard b_knights_bb = board.pieces(chess::PieceType::KNIGHT, chess::Color::BLACK);
    while (b_knights_bb) {
        chess::Bitboard att = chess::attacks::knight(b_knights_bb.pop());
        black_mobility += (att & black_filter).count();
    }
    chess::Bitboard b_bishops_bb = board.pieces(chess::PieceType::BISHOP, chess::Color::BLACK);
    while (b_bishops_bb) {
        chess::Bitboard att = chess::attacks::bishop(b_bishops_bb.pop(), occ);
        black_mobility += (att & black_filter).count();
    }
    chess::Bitboard b_rooks_bb = board.pieces(chess::PieceType::ROOK, chess::Color::BLACK);
    while (b_rooks_bb) {
        chess::Bitboard att = chess::attacks::rook(b_rooks_bb.pop(), occ);
        black_mobility += (att & black_filter).count();
    }
    chess::Bitboard b_queens_bb = board.pieces(chess::PieceType::QUEEN, chess::Color::BLACK);
    while (b_queens_bb) {
        chess::Bitboard att = chess::attacks::queen(b_queens_bb.pop(), occ);
        black_mobility += (att & black_filter).count();
    }

    const int MOBILITY_WEIGHT = 2;
    score += (white_mobility - black_mobility) * MOBILITY_WEIGHT;
    // =========================================================================
    // 4. KING SAFETY MECHANISM (STOCKFISH / GLAURUNG)
    // =========================================================================
    if (!is_endgame) { 
        // --- 4α. Ζώνη Λευκού Βασιλιά ---
        Square w_king_sq = board.kingSq(Color::WHITE);
        chess::Bitboard w_king_zone = chess::attacks::king(w_king_sq);
        int w_rank = w_king_sq.rank();
        int w_file = w_king_sq.file();
        if (w_rank < 7) {
            w_king_zone.set((w_rank + 1) * 8 + w_file);
            if (w_file > 0) w_king_zone.set((w_rank + 1) * 8 + (w_file - 1));
            if (w_file < 7) w_king_zone.set((w_rank + 1) * 8 + (w_file + 1));
        }

        // --- 4β. Ζώνη Μαύρου Βασιλιά ---
        Square b_king_sq = board.kingSq(Color::BLACK);
        chess::Bitboard b_king_zone = chess::attacks::king(b_king_sq);
        int b_rank = b_king_sq.rank();
        int b_file = b_king_sq.file();
        if (b_rank > 0) {
            b_king_zone.set((b_rank - 1) * 8 + b_file);
            if (b_file > 0) b_king_zone.set((b_rank - 1) * 8 + (b_file - 1));
            if (b_file < 7) b_king_zone.set((b_rank - 1) * 8 + (b_file + 1));
        }

        // --- 4γ. Καταμέτρηση Μονάδων Επίθεσης στα Λευκά (Από Μαύρα Κομμάτια) ---
        int white_king_attack_units = 0;
        int black_attacking_pieces = 0;

        chess::Bitboard b_k = board.pieces(chess::PieceType::KNIGHT, chess::Color::BLACK);
        while (b_k) { if (chess::attacks::knight(b_k.pop()) & w_king_zone) { white_king_attack_units += 2; black_attacking_pieces++; } }
        chess::Bitboard b_b = board.pieces(chess::PieceType::BISHOP, chess::Color::BLACK);
        while (b_b) { if (chess::attacks::bishop(b_b.pop(), occ) & w_king_zone) { white_king_attack_units += 2; black_attacking_pieces++; } }
        chess::Bitboard b_r = board.pieces(chess::PieceType::ROOK, chess::Color::BLACK);
        while (b_r) { if (chess::attacks::rook(b_r.pop(), occ) & w_king_zone) { white_king_attack_units += 3; black_attacking_pieces++; } }
        chess::Bitboard b_q = board.pieces(chess::PieceType::QUEEN, chess::Color::BLACK);
        while (b_q) { if (chess::attacks::queen(b_q.pop(), occ) & w_king_zone) { white_king_attack_units += 5; black_attacking_pieces++; } }

        if (black_attacking_pieces >= 2) {
            if (white_king_attack_units >= 100) white_king_attack_units = 99;
            int safety_penalty = SafetyTable[white_king_attack_units];
            
            // [MUST WIN] Αν το Μαύρο πρέπει να κερδίσει, ενισχύουμε την επιθετικότητά του κατά 40%
            if (must_win_color == chess::Color::BLACK) {
                safety_penalty = (safety_penalty * 140) / 100;
            }
            score -= safety_penalty;
        }
        // [MUST WIN] Ακόμα και με 1 κομμάτι, δίνουμε ένα μικρό κίνητρο στο Μαύρο να πιέσει τον Λευκό Βασιλιά
        else if (black_attacking_pieces == 1 && must_win_color == chess::Color::BLACK) {
            score -= white_king_attack_units * 8;
        }

        // --- 4δ. Καταμέτρηση Μονάδων Επίθεσης στα Μαύρα (Από Λευκά Κομμάτια) ---
        int black_king_attack_units = 0;
        int white_attacking_pieces = 0;

        chess::Bitboard w_k = board.pieces(chess::PieceType::KNIGHT, chess::Color::WHITE);
        while (w_k) { if (chess::attacks::knight(w_k.pop()) & b_king_zone) { black_king_attack_units += 2; white_attacking_pieces++; } }
        chess::Bitboard w_b = board.pieces(chess::PieceType::BISHOP, chess::Color::WHITE);
        while (w_b) { if (chess::attacks::bishop(w_b.pop(), occ) & b_king_zone) { black_king_attack_units += 2; white_attacking_pieces++; } }
        chess::Bitboard w_r = board.pieces(chess::PieceType::ROOK, chess::Color::WHITE);
        while (w_r) { if (chess::attacks::rook(w_r.pop(), occ) & b_king_zone) { black_king_attack_units += 3; white_attacking_pieces++; } }
        chess::Bitboard w_q = board.pieces(chess::PieceType::QUEEN, chess::Color::WHITE);
        while (w_q) { if (chess::attacks::queen(w_q.pop(), occ) & b_king_zone) { black_king_attack_units += 5; white_attacking_pieces++; } }

        if (white_attacking_pieces >= 2) {
            if (black_king_attack_units >= 100) black_king_attack_units = 99;
            int safety_bonus = SafetyTable[black_king_attack_units];
            
            // [MUST WIN] Αν το Λευκό πρέπει να κερδίσει, ενισχύουμε την επιθετικότητά του κατά 40%
            if (must_win_color == chess::Color::WHITE) {
                safety_bonus = (safety_bonus * 140) / 100;
            }
            score += safety_bonus;
        }
        // [MUST WIN] Ακόμα και με 1 κομμάτι, δίνουμε ένα μικρό κίνητρο στο Λευκό να πιέσει τον Μαύρο Βασιλιά
        else if (white_attacking_pieces == 1 && must_win_color == chess::Color::WHITE) {
            score += black_king_attack_units * 8;
        }
    }

// =========================================================================
// 6. ΓΝΩΣΗ ΓΙΑ ΜΑΤ ΜΕ ΑΞΙΩΜΑΤΙΚΟ ΚΑΙ ΙΠΠΟ (ΣΩΣΤΗ ΓΩΝΙΑ)
// =========================================================================
if (occ.count() <= 4) {
    Square w_king_sq = board.kingSq(chess::Color::WHITE);
    Square b_king_sq = board.kingSq(chess::Color::BLACK);
    
    // Λάμδα συνάρτηση για τον υπολογισμό της σκακιστικής απόστασης (Chebyshev / King Distance)
    auto square_distance = [](Square s1, Square s2) {
        return std::max(std::abs(static_cast<int>(s1.file()) - static_cast<int>(s2.file())),
                        std::abs(static_cast<int>(s1.rank()) - static_cast<int>(s2.rank())));
    };

    // Ορισμός των 4 γωνιών με βάση τη βιβλιοθήκη σου
    // Συνήθως: a1=0, h1=7, a8=56, h8=63
    Square corner_a1(0), corner_h1(7), corner_a8(56), corner_h8(63);

    // --- ΕΛΕΓΧΟΣ ΓΙΑ ΤΑ ΛΕΥΚΑ (Αξιωματικός + Ίππος εναντίον Βασιλιά) ---
    chess::Bitboard w_bishops_bb = board.pieces(chess::PieceType::BISHOP, chess::Color::WHITE);
    bool b_has_queen = board.pieces(chess::PieceType::QUEEN, chess::Color::BLACK).count() > 0;
    bool b_has_rook  = board.pieces(chess::PieceType::ROOK, chess::Color::BLACK).count() > 0;

    if (w_bishops_bb && !b_has_queen && !b_has_rook) {
        chess::Bitboard w_b_copy = w_bishops_bb;
        Square first_bishop = w_b_copy.pop();
        
        // Έλεγχος αν ο Αξιωματικός είναι σε λευκό τετράγωνο (όπως στην Python: (file + rank) % 2 != 0)
        bool is_light_squared = ((static_cast<int>(first_bishop.file()) + static_cast<int>(first_bishop.rank())) % 2 != 0);
        
        int dist_to_corner = 999;
        if (is_light_squared) {
            dist_to_corner = std::min(square_distance(b_king_sq, corner_h1), square_distance(b_king_sq, corner_a8));
        } else {
            dist_to_corner = std::min(square_distance(b_king_sq, corner_a1), square_distance(b_king_sq, corner_h8));
        }
        
        score += (7 - dist_to_corner) * 45;
        score += (7 - square_distance(w_king_sq, b_king_sq)) * 20;
    }

    // --- ΕΛΕΓΧΟΣ ΓΙΑ ΤΑ ΜΑΥΡΑ (Αξιωματικός + Ίππος εναντίον Βασιλιά) ---
    chess::Bitboard b_bishops_bb = board.pieces(chess::PieceType::BISHOP, chess::Color::BLACK);
    bool w_has_queen = board.pieces(chess::PieceType::QUEEN, chess::Color::WHITE).count() > 0;
    bool w_has_rook  = board.pieces(chess::PieceType::ROOK, chess::Color::WHITE).count() > 0;

    if (b_bishops_bb && !w_has_queen && !w_has_rook) {
        chess::Bitboard b_b_copy = b_bishops_bb;
        Square first_bishop = b_b_copy.pop();
        
        bool is_light_squared = ((static_cast<int>(first_bishop.file()) + static_cast<int>(first_bishop.rank())) % 2 != 0);
        
        int dist_to_corner = 999;
        if (is_light_squared) {
            dist_to_corner = std::min(square_distance(w_king_sq, corner_h1), square_distance(w_king_sq, corner_a8));
        } else {
            dist_to_corner = std::min(square_distance(w_king_sq, corner_a1), square_distance(w_king_sq, corner_h8));
        }
        
        score -= (7 - dist_to_corner) * 45;
        score -= (7 - square_distance(b_king_sq, w_king_sq)) * 20;
    }
}
// =========================================================================
// [ΠΡΩΤΟΣ ΠΑΓΚΟΣΜΙΑ] ΔΟΣΗ 1: ΑΣΦΥΞΙΑ ΤΟΥ ΒΑΣΙΛΙΑ (SUFFOCATION ENGINE)
// =========================================================================
if (!is_endgame) {
    chess::Bitboard occ = board.occ();
    chess::Square w_king = board.kingSq(chess::Color::WHITE);
    chess::Square b_king = board.kingSq(chess::Color::BLACK);

    // Όλα τα λευκά και μαύρα κομμάτια στη σκακιέρα
    chess::Bitboard white_pieces = board.us(chess::Color::WHITE);
    chess::Bitboard black_pieces = board.us(chess::Color::BLACK);

    // --- Ασφυξία για τον Μαύρο Βασιλιά (Επίθεση Λευκού) ---
    chess::Bitboard b_king_zone = chess::attacks::king(b_king);
    chess::Bitboard b_blocking_pieces = b_king_zone & black_pieces;
    
    while (b_blocking_pieces) {
        chess::Square sq = b_blocking_pieces.pop();
        
        // Υπολογίζουμε αν οποιοδήποτε Λευκό κομμάτι σημαδεύει αυτό το τετράγωνο (sq)
        chess::Bitboard pawn_attacks   = chess::attacks::pawn(chess::Color::BLACK, sq) & board.pieces(chess::PieceType::PAWN, chess::Color::WHITE);
        chess::Bitboard knight_attacks = chess::attacks::knight(sq) & board.pieces(chess::PieceType::KNIGHT, chess::Color::WHITE);
        chess::Bitboard bishop_attacks = chess::attacks::bishop(sq, occ) & board.pieces(chess::PieceType::BISHOP, chess::Color::WHITE);
        chess::Bitboard rook_attacks   = chess::attacks::rook(sq, occ) & board.pieces(chess::PieceType::ROOK, chess::Color::WHITE);
        chess::Bitboard queen_attacks  = chess::attacks::queen(sq, occ) & board.pieces(chess::PieceType::QUEEN, chess::Color::WHITE);

        // Αν έστω και ένα λευκό κομμάτι επιτίθεται, ο Μαύρος βασιλιάς πνίγεται!
        if (pawn_attacks || knight_attacks || bishop_attacks || rook_attacks || queen_attacks) {
            score += 15; 
        }
    }

    // --- Ασφυξία για τον Λευκό Βασιλιά (Επίθεση Μαύρου) ---
    chess::Bitboard w_king_zone = chess::attacks::king(w_king);
    chess::Bitboard w_blocking_pieces = w_king_zone & white_pieces;
    
    while (w_blocking_pieces) {
        chess::Square sq = w_blocking_pieces.pop();
        
        // Υπολογίζουμε αν οποιοδήποτε Μαύρο κομμάτι σημαδεύει αυτό το τετράγωνο (sq)
        chess::Bitboard pawn_attacks   = chess::attacks::pawn(chess::Color::WHITE, sq) & board.pieces(chess::PieceType::PAWN, chess::Color::BLACK);
        chess::Bitboard knight_attacks = chess::attacks::knight(sq) & board.pieces(chess::PieceType::KNIGHT, chess::Color::BLACK);
        chess::Bitboard bishop_attacks = chess::attacks::bishop(sq, occ) & board.pieces(chess::PieceType::BISHOP, chess::Color::BLACK);
        chess::Bitboard rook_attacks   = chess::attacks::rook(sq, occ) & board.pieces(chess::PieceType::ROOK, chess::Color::BLACK);
        chess::Bitboard queen_attacks  = chess::attacks::queen(sq, occ) & board.pieces(chess::PieceType::QUEEN, chess::Color::BLACK);

        if (pawn_attacks || knight_attacks || bishop_attacks || rook_attacks || queen_attacks) {
            score -= 15; 
        }
    }
}
// =========================================================================
// =========================================================================
// [ΠΡΩΤΟΣ ΠΑΓΚΟΣΜΙΑ] ΔΟΣΗ 2: ΤΑΚΤΙΚΟ ΧΑΟΣ (CHAOS ENGINE)
// =========================================================================
if (!is_endgame) {
    int chaos_tension_count = 0;
    chess::Bitboard occ = board.occ();

    // Σαρώνουμε τα κομμάτια στο κέντρο της σκακιέρας (Ranks 3,4,5,6 και Files B έως G)
    for (int sq = 0; sq < 64; ++sq) {
        chess::Square cell(sq);
        
        // Μετατροπή των Rank και File σε int για να μη μπερδεύεται ο compiler
        int r_idx = static_cast<int>(cell.rank());
        int f_idx = static_cast<int>(cell.file());
        
        // Φίλτρο για το κέντρο της σκακιέρας (Ranks 2-5 και Files 1-6)
        if (r_idx >= 2 && r_idx <= 5 && f_idx >= 1 && f_idx <= 6) {
            Piece p = board.at(cell);
            if (p == Piece::NONE || p.type() == PieceType::KING) continue;

            chess::Bitboard pawn_attacks, knight_attacks, bishop_attacks, rook_attacks, queen_attacks;
            bool is_under_attack = false;

            // Αν το κομμάτι είναι ΛΕΥΚΟ, ελέγχουμε αν του επιτίθενται τα ΜΑΥΡΑ
            if (p.color() == chess::Color::WHITE) {
                pawn_attacks   = chess::attacks::pawn(chess::Color::WHITE, cell) & board.pieces(chess::PieceType::PAWN, chess::Color::BLACK);
                knight_attacks = chess::attacks::knight(cell) & board.pieces(chess::PieceType::KNIGHT, chess::Color::BLACK);
                bishop_attacks = chess::attacks::bishop(cell, occ) & board.pieces(chess::PieceType::BISHOP, chess::Color::BLACK);
                rook_attacks   = chess::attacks::rook(cell, occ) & board.pieces(chess::PieceType::ROOK, chess::Color::BLACK);
                queen_attacks  = chess::attacks::queen(cell, occ) & board.pieces(chess::PieceType::QUEEN, chess::Color::BLACK);
                
                if (pawn_attacks || knight_attacks || bishop_attacks || rook_attacks || queen_attacks) {
                    is_under_attack = true;
                }
            }
            // Αν το κομμάτι είναι ΜΑΥΡΟ, ελέγχουμε αν του επιτίθενται τα ΛΕΥΚΑ
            else {
                pawn_attacks   = chess::attacks::pawn(chess::Color::BLACK, cell) & board.pieces(chess::PieceType::PAWN, chess::Color::WHITE);
                knight_attacks = chess::attacks::knight(cell) & board.pieces(chess::PieceType::KNIGHT, chess::Color::WHITE);
                bishop_attacks = chess::attacks::bishop(cell, occ) & board.pieces(chess::PieceType::BISHOP, chess::Color::WHITE);
                rook_attacks   = chess::attacks::rook(cell, occ) & board.pieces(chess::PieceType::ROOK, chess::Color::WHITE);
                queen_attacks  = chess::attacks::queen(cell, occ) & board.pieces(chess::PieceType::QUEEN, chess::Color::WHITE);
                
                if (pawn_attacks || knight_attacks || bishop_attacks || rook_attacks || queen_attacks) {
                    is_under_attack = true;
                }
            }

            if (is_under_attack) {
                chaos_tension_count++;
            }
        }
    }

    // Αν υπάρχουν 3 ή περισσότερα κομμάτια που απειλούνται ταυτόχρονα στο κέντρο, η σκακιέρα φλέγεται!
    if (chaos_tension_count >= 3) {
        if (board.sideToMove() == chess::Color::WHITE) score += 10;
        else score -= 10;
    }
}

// =========================================================================
// [ΠΡΩΤΟΣ ΠΑΓΚΟΣΜΙΑ] ΔΟΣΗ 3: ΥΠΕΡΟΧΗ ΧΩΡΟΥ (SPACE ADVANTAGE ENGINE)
// =========================================================================
if (!is_endgame) {
    int white_space_bonus = 0;
    int black_space_bonus = 0;

    chess::Bitboard w_pawns = board.pieces(chess::PieceType::PAWN, chess::Color::WHITE);
    chess::Bitboard b_pawns = board.pieces(chess::PieceType::PAWN, chess::Color::BLACK);

    // Αρχικοποίηση άδειων bitboards με τον σωστό τρόπο της βιβλιοθήκης σας
    chess::Bitboard w_pawn_attacks = chess::Bitboard(0);
    chess::Bitboard b_pawn_attacks = chess::Bitboard(0);

    // Υπολογισμός όλων των τετραγώνων που ελέγχουν τα λευκά πιόνια
    chess::Bitboard w_pawns_copy = w_pawns;
    while (w_pawns_copy) {
        chess::Square sq = w_pawns_copy.pop();
        w_pawn_attacks |= chess::attacks::pawn(chess::Color::WHITE, sq);
    }

    // Υπολογισμός όλων των τετραγώνων που ελέγχουν τα μαύρα πιόνια
    chess::Bitboard b_pawns_copy = b_pawns;
    while (b_pawns_copy) {
        chess::Square sq = b_pawns_copy.pop();
        b_pawn_attacks |= chess::attacks::pawn(chess::Color::BLACK, sq);
    }

    // Σαρώνουμε τη σκακιέρα για να βρούμε εδαφική υπεροχή
    for (int sq = 0; sq < 64; ++sq) {
        chess::Square cell(sq);
        int r_idx = static_cast<int>(cell.rank());

        // --- Υπεροχή Χώρου για τον Λευκό (Ranks 4 και 5) ---
        if (r_idx == 4 || r_idx == 5) {
            if ((chess::Bitboard::fromSquare(cell) & w_pawn_attacks) && !(chess::Bitboard::fromSquare(cell) & b_pawn_attacks)) {
                white_space_bonus += 5; 

                Piece p = board.at(cell);
                if (p != Piece::NONE && p.color() == chess::Color::WHITE && 
                   (p.type() == PieceType::KNIGHT || p.type() == PieceType::BISHOP)) {
                    white_space_bonus += 25; 
                }
            }
        }

        // --- Υπεροχή Χώρου για τον Μαύρο (Ranks 2 και 3) ---
        if (r_idx == 2 || r_idx == 3) {
            if ((chess::Bitboard::fromSquare(cell) & b_pawn_attacks) && !(chess::Bitboard::fromSquare(cell) & w_pawn_attacks)) {
                black_space_bonus += 5;

                Piece p = board.at(cell);
                if (p != Piece::NONE && p.color() == chess::Color::BLACK && 
                   (p.type() == PieceType::KNIGHT || p.type() == PieceType::BISHOP)) {
                    black_space_bonus += 25;
                }
            }
        }
    }

    // Προσθήκη του Space Advantage στο τελικό score
    score += (white_space_bonus - black_space_bonus);
}

// =========================================================================
// [ΠΕΙΡΑΜΑΤΙΚΟ - INSANE MODE] ΔΟΣΗ 4: ΤΟ ΑΚΡΑΙΟ ΜΑΓΝΗΤΙΚΟ ΠΕΔΙΟ
// =========================================================================
if (!is_endgame) {
    int white_magnet_bonus = 0;
    int black_space_magnet = 0;

    chess::Square w_king = board.kingSq(chess::Color::WHITE);
    chess::Square b_king = board.kingSq(chess::Color::BLACK);

    for (int sq = 0; sq < 64; ++sq) {
        chess::Square cell(sq);
        Piece p = board.at(cell);
        
        if (p == Piece::NONE || p.type() == PieceType::KING || p.type() == PieceType::PAWN) continue;

        int f_idx = static_cast<int>(cell.file());
        int r_idx = static_cast<int>(cell.rank());

        // --- ΑΚΡΑΙΟΙ ΠΕΙΡΑΜΑΤΙΚΟΙ ΠΟΛΛΑΠΛΑΣΙΑΣΤΕΣ ---
        int piece_multiplier = 4; // Πύργος (*10)
        if (p.type() == PieceType::QUEEN)   piece_multiplier = 5; // Βασίλισσα (*30) -> Απόλυτος Κυνηγός
        if (p.type() == PieceType::KNIGHT)  piece_multiplier = 3; // Ίππος (*20)
        if (p.type() == PieceType::BISHOP)  piece_multiplier = 3; // Αξιωματικός (*15)

        // --- Αν το κομμάτι είναι ΛΕΥΚΟ, έλκεται από τον ΜΑΥΡΟ Βασιλιά ---
        if (p.color() == chess::Color::WHITE) {
            int b_king_f = static_cast<int>(b_king.file());
            int b_king_r = static_cast<int>(b_king.rank());
            
            int distance = std::max(std::abs(f_idx - b_king_f), std::abs(r_idx - b_king_r));
            
            // Υπολογισμός του ακραίου bonus
            white_magnet_bonus += (7 - distance) * piece_multiplier; 
        }
        // --- Αν το κομμάτι είναι ΜΑΥΡΟ, έλκεται από τον ΛΕΥΚΟ Βασιλιά ---
        else {
            int w_king_f = static_cast<int>(w_king.file());
            int w_king_r = static_cast<int>(w_king.rank());
            
            int distance = std::max(std::abs(f_idx - w_king_f), std::abs(r_idx - w_king_r));
            
            black_space_magnet += (7 - distance) * piece_multiplier;
        }
    }

    // Προσθέτουμε την ακραία μαγνητική έλξη στο τελικό score
    score += (white_magnet_bonus - black_space_magnet);
}

    return (board.sideToMove() == chess::Color::WHITE) ? score : -score;
}


// ============================================================================
// --- ΟΛΟΚΛΗΡΩΜΕΝΟ & ΣΥΜΒΑΤΟ MOVE ORDERING (ΧΩΡΙΣ CONST) ---
// // Έλεγχος αν μια κίνηση είναι ήρεμη (Quiet Move) - Απαραίτητη για όλο το πρόγραμμα!
bool is_quiet(chess::Board& board, chess::Move move) {
    return !board.isCapture(move) && move.typeOf() != chess::Move::PROMOTION;
}

// Βαθμολόγηση της κίνησης σύμφωνα με τα πρότυπα (Staged Move Ordering)
int order_score(chess::Board& board, chess::Move move, int ply, chess::Move tt_move) {
    // 1. Transposition Table Move - Απόλυτη, ύψιστη προτεραιότητα
    if (move == tt_move) {
        return 5000000;
    }

    // 2. Προαγωγές Πιονιών (Promotions)
    if (move.typeOf() == chess::Move::PROMOTION) {
        if (move.promotionType() == chess::PieceType::QUEEN) {
            return 3000000; 
        } else {
            return 2500000;
        }
    }
    
    // 3. Αιχμαλωτίσεις (Captures) με χρήση MVV-LVA
    if (board.isCapture(move)) {
        chess::PieceType attacker = board.at(move.from()).type();
        chess::PieceType victim = board.at(move.to()).type();
        
        // Σταθερός πίνακας τιμών κομματιών
        const int vals[] = { 0, 100, 300, 300, 500, 900, 10000 };
        int attacker_val = vals[static_cast<int>(attacker)];
        int victim_val = vals[static_cast<int>(victim)];
        
        int score = 2000000 + (victim_val * 10) - attacker_val;

        // Επιπλέον ποινή αν επιτιθέμεθα με μεγαλύτερο κομμάτι σε προστατευμένο μικρότερο
        if (attacker_val > victim_val && board.isAttacked(move.to(), ~board.sideToMove())) {
            score -= 500000;
        }
        return score;
    }
    
    uint16_t move_raw = move.move();
    int from = move.from().index();
    int to = move.to().index();

    // 4. Killer Moves
    if (ply < 64) {
        if (KILLERS[ply][0] == move_raw) return 1000000;
        if (KILLERS[ply][1] == move_raw) return 900000;
    }
    
    // 5. History Heuristic
    return HISTORY[from][to];
}


// 1. Έκδοση για την Alpha-Beta (χρησιμοποιεί chess::Move για μέγιστη ταχύτητα)
std::vector<chess::Move> order_moves(chess::Board& board, chess::Movelist& moves, chess::Move tt_move, int ply) {
    std::vector<std::pair<int, chess::Move>> scored_moves;
    scored_moves.reserve(moves.size());
    
    for (size_t i = 0; i < moves.size(); ++i) {
        scored_moves.push_back({order_score(board, moves[i], ply, tt_move), moves[i]});
    }
    
    std::sort(scored_moves.begin(), scored_moves.end(), [](const std::pair<int, chess::Move>& a, const std::pair<int, chess::Move>& b) {
        return a.first > b.first;
    });
    
    std::vector<chess::Move> result;
    result.reserve(moves.size());
    for (size_t i = 0; i < scored_moves.size(); ++i) {
        result.push_back(scored_moves[i].second);
    }
    return result;
}

// 2. Έκδοση συμβατότητας (για τη Root Search και Iterative Deepening που στέλνουν string)
std::vector<chess::Move> order_moves(chess::Board& board, chess::Movelist& moves, const std::string& tt_best_uci, int ply) {
    chess::Move tt_move = chess::Move::NO_MOVE;
    
    if (!tt_best_uci.empty() && tt_best_uci != "none") {
        for (size_t i = 0; i < moves.size(); ++i) {
            if (chess::uci::moveToUci(moves[i]) == tt_best_uci) {
                tt_move = moves[i];
                break;
            }
        }
    }
    
    return order_moves(board, moves, tt_move, ply);
}


// Βοηθητική συνάρτηση για την αξία των κομματιών (χρησιμοποιείται στο MVV-LVA και Delta Pruning)
int get_piece_value(PieceType pt) {
    if (pt == PieceType::PAWN)   return 100;
    if (pt == PieceType::KNIGHT) return 300;
    if (pt == PieceType::BISHOP) return 300;
    if (pt == PieceType::ROOK)   return 500;
    if (pt == PieceType::QUEEN)  return 900;
    return 0;
}

bool see_ge(const chess::Board& board, chess::Move mv, int threshold);


// --- Επαγγελματική Quiescence Search (Turbo 30+ Edition) ---
int quiescence(int alpha, int beta, chess::Board& board) {
    // 1. ΕΛΕΓΧΟΣ ΧΡΟΝΟΥ (Κάθε 2048 κόμβους, όπως στην alphabeta)
    NODES++;
    if ((NODES & 2047) == 0) {
        auto current_time = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(current_time - start_time).count();
        if (elapsed >= MAX_SEARCH_TIME_MS) {
            ai_interrupt_flag.store(true);
        }
        if (ai_interrupt_flag.load()) throw SearchInterruptException();
    }

    int alpha_orig = alpha;
    bool is_pv = (beta - alpha > 1);

    // 2. TRANSPOSITION TABLE LOOKUP (Κόβει τις μεταθέσεις συλλήψεων!)
    uint64_t current_hash = board.hash();
    int tt_index = current_hash % TT_SIZE;
    chess::Move tt_move = chess::Move::NO_MOVE;

    if (main_tt_table[tt_index].valid && main_tt_table[tt_index].hash == current_hash) {
        tt_move = main_tt_table[tt_index].best_move;
        int tt_score = main_tt_table[tt_index].score;
        bool is_mate_score = (tt_score > MATE_VALUE - 100 || tt_score < -MATE_VALUE + 100);

        if (!is_mate_score && !is_pv) {
            int tt_flag = main_tt_table[tt_index].flag;
            if (tt_flag == 0) return tt_score;
            if (tt_flag == 1 && tt_score <= alpha) return alpha;
            if (tt_flag == 2 && tt_score >= beta)  return beta;
        }
    }

    bool in_check = board.inCheck();
    int stand_pat = -MATE_VALUE * 2;

    // 3. STAND-PAT (Μόνο αν ΔΕΝ είμαστε σε σαχ!)
    if (!in_check) {
        stand_pat = evaluate_board(board);
        if (stand_pat >= beta) return beta;
        if (stand_pat > alpha) alpha = stand_pat;
    }

    // 4. ΠΑΡΑΓΩΓΗ ΚΙΝΗΣΕΩΝ (Αν είμαστε σε σαχ, παράγουμε ΟΛΕΣ τις νόμιμες διαφυγές!)
    chess::Movelist moves;
    if (in_check) {
        chess::movegen::legalmoves<chess::movegen::MoveGenType::ALL>(moves, board);
        if (moves.size() == 0) return -MATE_VALUE + 50; // Ματ!
    } else {
        chess::movegen::legalmoves<chess::movegen::MoveGenType::CAPTURE>(moves, board);
    }

    // 5. MVV-LVA + TT Move Ordering
    int move_scores[256] = {0};
    for (size_t i = 0; i < moves.size(); i++) {
        chess::Move mv = moves[i];
        if (mv == tt_move) {
            move_scores[i] = 1000000;
        } else if (board.isCapture(mv)) {
            chess::PieceType victim = board.at(mv.to()).type();
            chess::PieceType attacker = board.at(mv.from()).type();
            move_scores[i] = get_piece_value(victim) * 10 - get_piece_value(attacker) + 10000;
        } else {
            // Ήσυχες διαφυγές από σαχ
            move_scores[i] = HISTORY[mv.from().index()][mv.to().index()];
        }
    }

    int best_score = in_check ? -MATE_VALUE * 2 : stand_pat;
    chess::Move local_best_move = chess::Move::NO_MOVE;

    // 6. LOOP ΑΝΑΖΗΤΗΣΗΣ
    for (size_t i = 0; i < moves.size(); i++) {
        size_t best_index = i;
        for (size_t j = i + 1; j < moves.size(); j++) {
            if (move_scores[j] > move_scores[best_index]) {
                best_index = j;
            }
        }
        if (best_index != i) {
            std::swap(moves[i], moves[best_index]);
            std::swap(move_scores[i], move_scores[best_index]);
        }

        chess::Move mv = moves[i];
        bool is_capture = board.isCapture(mv);
        bool is_promotion = (mv.typeOf() == chess::Move::PROMOTION);

        if (!in_check) {
            chess::PieceType victim = board.at(mv.to()).type();

            // A. DELTA PRUNING (Πιο σφιχτό: 150 αντί για 200)
            if (!is_promotion && stand_pat + get_piece_value(victim) + 150 < alpha) {
                continue;
            }

            // B. [TURBO] SEE PRUNING: Πετάμε χαμένες ανταλλαγές αμέσως!
            if (!is_promotion && !see_ge(board, mv, -10)) {
                continue;
            }
        }

        board.makeMove(mv);
        int score = 0;
        try {
            score = -quiescence(-beta, -alpha, board);
        } catch (const SearchInterruptException&) {
            board.unmakeMove(mv);
            throw;
        }
        board.unmakeMove(mv);

        if (score > best_score) {
            best_score = score;
            local_best_move = mv;
        }

        if (score >= beta) {
            // Αποθήκευση Beta Cutoff στο TT (αν δεν υπάρχει ήδη βαθύτερη εγγραφή)
            if (!main_tt_table[tt_index].valid || main_tt_table[tt_index].depth <= 0) {
                MainTTEntry entry;
                entry.hash = current_hash;
                entry.depth = 0;
                entry.score = score;
                entry.best_move = mv;
                entry.flag = 2;
                entry.valid = true;
                main_tt_table[tt_index] = entry;
            }
            return beta;
        }

        if (score > alpha) {
            alpha = score;
        }
    }

    // 7. ΑΠΟΘΗΚΕΥΣΗ ΣΤΟ TT
    if (!main_tt_table[tt_index].valid || main_tt_table[tt_index].depth <= 0) {
        MainTTEntry entry;
        entry.hash = current_hash;
        entry.depth = 0;
        entry.score = best_score;
        entry.best_move = local_best_move;
        entry.flag = (best_score <= alpha_orig) ? 1 : 0;
        entry.valid = true;
        main_tt_table[tt_index] = entry;
    }

    return best_score;
}

bool was_tt_move = false; // <-- Προσθέστε αυτή τη γραμμή εδώ!

// Ξεχωριστός πίνακας για κάθε thread (Master & Helpers) ώστε να μην μπερδεύεται το Singular Search
thread_local chess::Move EXCLUDED_MOVE[128];

// Αποθήκευση στατικής αξιολόγησης ανά ply για το "Improving" heuristic
int STATIC_EVAL_STACK[128] = {0};

// Αξίες κομματιών για SEE (Pawn, Knight, Bishop, Rook, Queen, King)
constexpr int SEE_VALUES[7] = { 100, 300, 310, 500, 950, 20000, 0 };

// Βοηθητική: Επιστρέφει τον λιγότερο πολύτιμο επιτιθέμενο σε ένα τετράγωνο (LVA)
inline chess::Bitboard get_smallest_attacker(const chess::Board& board, chess::Square sq, chess::Color side, chess::Bitboard occ, chess::PieceType& attacker_pt) {
    // 1. Πιόνια
    chess::Bitboard pawns = board.pieces(chess::PieceType::PAWN, side) & occ;
    chess::Bitboard pawn_attacks = chess::attacks::pawn(~side, sq) & pawns;
    if (pawn_attacks) {
        attacker_pt = chess::PieceType::PAWN;
        return chess::Bitboard(1ULL << pawn_attacks.lsb());
    }

    // 2. Ίπποι
    chess::Bitboard knights = board.pieces(chess::PieceType::KNIGHT, side) & occ;
    chess::Bitboard knight_attacks = chess::attacks::knight(sq) & knights;
    if (knight_attacks) {
        attacker_pt = chess::PieceType::KNIGHT;
        return chess::Bitboard(1ULL << knight_attacks.lsb());
    }

    // 3. Αξιωματικοί
    chess::Bitboard bishops = board.pieces(chess::PieceType::BISHOP, side) & occ;
    chess::Bitboard bishop_attacks = chess::attacks::bishop(sq, occ) & bishops;
    if (bishop_attacks) {
        attacker_pt = chess::PieceType::BISHOP;
        return chess::Bitboard(1ULL << bishop_attacks.lsb());
    }

    // 4. Πύργοι
    chess::Bitboard rooks = board.pieces(chess::PieceType::ROOK, side) & occ;
    chess::Bitboard rook_attacks = chess::attacks::rook(sq, occ) & rooks;
    if (rook_attacks) {
        attacker_pt = chess::PieceType::ROOK;
        return chess::Bitboard(1ULL << rook_attacks.lsb());
    }

    // 5. Βασίλισσες
    chess::Bitboard queens = board.pieces(chess::PieceType::QUEEN, side) & occ;
    chess::Bitboard queen_attacks = chess::attacks::queen(sq, occ) & queens;
    if (queen_attacks) {
        attacker_pt = chess::PieceType::QUEEN;
        return chess::Bitboard(1ULL << queen_attacks.lsb());
    }

    // 6. Βασιλιάς
    chess::Bitboard kings = board.pieces(chess::PieceType::KING, side) & occ;
    chess::Bitboard king_attacks = chess::attacks::king(sq) & kings;
    if (king_attacks) {
        attacker_pt = chess::PieceType::KING;
        return chess::Bitboard(1ULL << king_attacks.lsb());
    }

    attacker_pt = chess::PieceType::NONE;
    return 0ULL;
}

// Fast Static Exchange Evaluation: Επιστρέφει true αν η ανταλλαγή κερδίζει >= threshold
bool see_ge(const chess::Board& board, chess::Move mv, int threshold) {
    if (mv.typeOf() != chess::Move::NORMAL && mv.typeOf() != chess::Move::ENPASSANT) {
        return true; // Promotions/Castles τα αφήνουμε να περάσουν
    }

    chess::Square from = mv.from();
    chess::Square to = mv.to();

    int victim_val = (mv.typeOf() == chess::Move::ENPASSANT) 
                     ? SEE_VALUES[0] 
                     : SEE_VALUES[(int)board.at(to).type()];

    int swap = victim_val - threshold;
    if (swap < 0) return false; // Ακόμα κι αν δεν το πάρει πίσω, δεν φτάνει το threshold

    int next_victim = SEE_VALUES[(int)board.at(from).type()];
    swap = next_victim - swap;
    if (swap <= 0) return true; // Ακόμα κι αν χάσουμε το κομμάτι μας, είμαστε >= threshold!

    chess::Bitboard occ = board.occ();
    occ ^= (1ULL << from.index());
    occ |= (1ULL << to.index());
    if (mv.typeOf() == chess::Move::ENPASSANT) {
        int ep_sq = to.index() ^ 8;
        occ ^= (1ULL << ep_sq);
    }

    chess::Color side = ~board.sideToMove();
    int res = 1; // 1 = ο αρχικός επιτιθέμενος κερδίζει, 0 = χάνει

    while (true) {
        chess::PieceType pt;
        chess::Bitboard attacker_bb = get_smallest_attacker(board, to, side, occ, pt);
        if (!attacker_bb) break; // Δεν υπάρχουν άλλοι επιτιθέμενοι

        occ ^= attacker_bb; // Αφαιρούμε τον επιτιθέμενο (αποκαλύπτοντας και τυχόν x-rays!)
        res ^= 1;

        if (pt == chess::PieceType::KING) {
            // Αν χτυπάει ο Βασιλιάς και ο αντίπαλος έχει κι άλλους επιτιθέμενους, ο Βασιλιάς χάνει
            chess::PieceType dummy;
            if (get_smallest_attacker(board, to, ~side, occ, dummy)) {
                res ^= 1;
            }
            break;
        }

        swap = SEE_VALUES[(int)pt] - swap;
        if (swap < res) break;

        side = ~side;
    }

    return (bool)res;
}

thread_local chess::Move PV_TABLE[128][128];
thread_local int PV_LENGTH[128];
std::atomic<bool> is_pondering(false);
std::atomic<long long> search_start_ms(0);


int alphabeta(int alpha, int beta, int depth, chess::Board& board, int ply, chess::Move& best_move) {
    int alpha_orig = alpha;
    bool is_pv = (beta - alpha > 1);
        if (ply < 128) {
        PV_LENGTH[ply] = ply;
    }


    // --- 1. ΕΛΕΓΧΟΣ ΧΡΟΝΟΥ (Μόνο κάθε 2048 κόμβους) ---
    NODES++;
    if ((NODES & 2047) == 0) { 
        if (!is_pondering.load(std::memory_order_relaxed)) {
            long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            long long elapsed = now_ms - search_start_ms.load(std::memory_order_relaxed);
            
            if (elapsed >= MAX_SEARCH_TIME_MS) {
                ai_interrupt_flag.store(true);
            }
        }
        if (ai_interrupt_flag.load(std::memory_order_relaxed)) throw SearchInterruptException();
    }


    // --- 2. ΕΛΕΓΧΟΣ ΕΠΑΝΑΛΗΨΕΩΝ & ΚΑΝΟΝΑ 50 ΚΙΝΗΣΕΩΝ ---
    if (ply > 0) {
        if (board.halfMoveClock() >= 100) return 0;
        if (board.halfMoveClock() >= 4 && board.isRepetition(1)) return 0;
    }
    
    if (depth <= 0) return quiescence(alpha, beta, board);

    // --- MATE DISTANCE PRUNING ---
    int mated_score = -MATE_VALUE + ply;
    int mate_score  =  MATE_VALUE - ply;
    if (alpha < mated_score) alpha = mated_score;
    if (beta > mate_score)   beta = mate_score;
    if (alpha >= beta) return alpha;

    // --- TRANSPOSITION TABLE LOOKUP ---
    uint64_t current_hash = board.hash(); 
    int tt_index = current_hash % TT_SIZE;
    chess::Move tt_move = chess::Move::NO_MOVE;
    bool tt_hit = false;

    if (main_tt_table[tt_index].valid && main_tt_table[tt_index].hash == current_hash) {
        tt_hit = true;
        tt_move = main_tt_table[tt_index].best_move;
        
        int tt_score = main_tt_table[tt_index].score;
        if (tt_score > MATE_VALUE - 100)       tt_score -= ply;
        else if (tt_score < -MATE_VALUE + 100) tt_score += ply;

        bool is_mate_score = (tt_score > MATE_VALUE - 100 || tt_score < -MATE_VALUE + 100);
        int tt_flag = main_tt_table[tt_index].flag;

        // Ενεργοποιημένο EXACT cutoff ακόμα και σε PV nodes (ply > 0)
        if (main_tt_table[tt_index].depth >= depth && !is_mate_score && ply > 0) {
            if (tt_flag == 0) return tt_score;
            if (!is_pv) {
                if (tt_flag == 1 && tt_score <= alpha) return alpha; 
                if (tt_flag == 2 && tt_score >= beta)  return beta;  
            }
        }
    }

    bool in_check = board.inCheck();
    int static_eval = 0;
    bool improving = false;

    if (!in_check) {
        static_eval = evaluate_board(board);
        if (ply < 128) {
            STATIC_EVAL_STACK[ply] = static_eval;
            if (ply >= 2 && STATIC_EVAL_STACK[ply - 2] != 0) {
                improving = (static_eval > STATIC_EVAL_STACK[ply - 2]);
            } else {
                improving = true;
            }
        }
    } else if (ply < 128) {
        STATIC_EVAL_STACK[ply] = 0;
    }

    // --- [TURBO 1] REVERSE FUTILITY PRUNING (Ενισχυμένο + Improving) ---
    if (!in_check && !is_pv && depth <= 8 && beta < MATE_VALUE - 100) {
        int rfp_margin = (improving ? 70 : 55) * depth;
        if (static_eval - rfp_margin >= beta) {
            return static_eval - rfp_margin;
        }
    }

    // --- RAZORING ---
    if (!in_check && !is_pv && depth <= 3 && alpha < MATE_VALUE - 100) {
        if (static_eval < alpha - 250 * depth) {
            int q_score = quiescence(alpha, beta, board);
            if (q_score <= alpha) return q_score; 
        }
    }

    // --- NULL MOVE PRUNING (Επιθετικό R + επιτρέπεται και σε endgame με κομμάτια) ---
    bool has_pieces = (board.pieces(chess::PieceType::KNIGHT, board.sideToMove()) |
                       board.pieces(chess::PieceType::BISHOP, board.sideToMove()) |
                       board.pieces(chess::PieceType::ROOK,   board.sideToMove()) |
                       board.pieces(chess::PieceType::QUEEN,  board.sideToMove())).count() > 0;

    if (depth >= 3 && !in_check && !is_pv && has_pieces && ply > 0 && beta < MATE_VALUE - 100 && static_eval >= beta) {
        board.makeNullMove();
        
        chess::Move null_best_move = chess::Move::NO_MOVE;
        int R = 3 + (depth / 3) + std::min(3, (static_eval - beta) / 180) + (!improving ? 1 : 0); 
        int null_score = 0;
        
        try {
            null_score = -alphabeta(-beta, -beta + 1, depth - 1 - R, board, ply + 1, null_best_move);
        }
        catch (const SearchInterruptException&) {
            board.unmakeNullMove();
            throw;
        }
        board.unmakeNullMove();

        if (null_score >= beta) return beta; 
    }

    // --- [TURBO NEW] PROBCUT ---
    if (!is_pv && !in_check && depth >= 5 && std::abs(beta) < MATE_VALUE - 100) {
        int probcut_beta = beta + 180;
        int probcut_depth = depth - 4;
        
        chess::Movelist cap_moves;
        chess::movegen::legalmoves<chess::movegen::MoveGenType::CAPTURE>(cap_moves, board);
        
        for (size_t i = 0; i < cap_moves.size(); i++) {
            chess::Move cmv = cap_moves[i];
            if (!see_ge(board, cmv, probcut_beta - static_eval)) continue;

            board.makeMove(cmv);
            chess::Move dummy_mv = chess::Move::NO_MOVE;
            int pc_score = 0;
            try {
                pc_score = -quiescence(-probcut_beta, -probcut_beta + 1, board);
                if (pc_score >= probcut_beta && probcut_depth > 0) {
                    pc_score = -alphabeta(-probcut_beta, -probcut_beta + 1, probcut_depth, board, ply + 1, dummy_mv);
                }
            } catch (const SearchInterruptException&) {
                board.unmakeMove(cmv);
                throw;
            }
            board.unmakeMove(cmv);

            if (pc_score >= probcut_beta) {
                return pc_score;
            }
        }
    }

    // --- [TURBO 2] INTERNAL ITERATIVE REDUCTIONS (IIR) ---
    if (depth >= 4 && (!tt_hit || tt_move == chess::Move::NO_MOVE)) {
        depth--;
    }

    // Παραγωγή νόμιμων κινήσεων
    chess::Movelist moves;
    chess::movegen::legalmoves<chess::movegen::MoveGenType::ALL>(moves, board);
    
    chess::Square enemy_king_sq = board.kingSq(~board.sideToMove());
    chess::Bitboard enemy_king_zone = chess::attacks::king(enemy_king_sq);

    // --- MOVE ORDERING (Με SEE για διαχωρισμό καλών/κακών συλλήψεων) ---
    int move_scores[256] = {0}; 
    for (size_t i = 0; i < moves.size(); i++) {
        chess::Move mv = moves[i];
        
        if (mv == tt_move) {
            move_scores[i] = 2000000; 
        }
        else if (board.isCapture(mv)) {
            int victim = (int)board.at(mv.to()).type();
            int attacker = (int)board.at(mv.from()).type();
            if (see_ge(board, mv, -10)) {
                move_scores[i] = 1000000 + (victim * 100) - attacker;
            } else {
                move_scores[i] = 300000 + (victim * 100) - attacker;
            }
        } else {
            if (ply < 64 && mv.move() == KILLERS[ply][0])      move_scores[i] = 900000;
            else if (ply < 64 && mv.move() == KILLERS[ply][1]) move_scores[i] = 800000;
            else                                               move_scores[i] = 400000 + HISTORY[mv.from().index()][mv.to().index()];
        }
    }
    int score;
    int legal_moves_searched = 0;
    chess::Move local_best_move = chess::Move::NO_MOVE;
    int best_score = -MATE_VALUE * 2;
    bool can_futility_prune = (depth <= 6 && !in_check && !is_pv && alpha < MATE_VALUE - 100 && (static_eval + (improving ? 105 : 85) * depth <= alpha));

    chess::Move quiets_tried[64];
    int quiets_count = 0;

    // Loop αναζήτησης κινήσεων (Incremental Selection Sort)
    for (size_t i = 0; i < moves.size(); i++) {
        // Βρίσκουμε μόνο την καλύτερη επόμενη κίνηση (αν γίνει cutoff, γλιτώνουμε τα υπόλοιπα swaps!)
        size_t best_idx = i;
        for (size_t j = i + 1; j < moves.size(); j++) {
            if (move_scores[j] > move_scores[best_idx]) {
                best_idx = j;
            }
        }
        if (best_idx != i) {
            std::swap(moves[i], moves[best_idx]);
            std::swap(move_scores[i], move_scores[best_idx]);
        }

        chess::Move mv = moves[i];
        bool capture = board.isCapture(mv); 
        bool is_promotion = (mv.typeOf() == chess::Move::PROMOTION);

        // Έλεγχος επίθεσης στη ζώνη του Βασιλιά
        chess::PieceType pt = board.at(mv.from()).type();
        chess::Bitboard attacks_from_to = 0ULL;
        if (pt == chess::PieceType::KNIGHT)      attacks_from_to = chess::attacks::knight(mv.to());
        else if (pt == chess::PieceType::BISHOP) attacks_from_to = chess::attacks::bishop(mv.to(), board.occ());
        else if (pt == chess::PieceType::ROOK)   attacks_from_to = chess::attacks::rook(mv.to(), board.occ());
        else if (pt == chess::PieceType::QUEEN)  attacks_from_to = chess::attacks::queen(mv.to(), board.occ());
        
        bool attacks_enemy_king = (attacks_from_to & enemy_king_zone) != 0ULL;
        bool is_tactical = (capture || is_promotion || attacks_enemy_king);

        // --- [TURBO 3] LATE MOVE PRUNING (LMP) ---
        if (!is_pv && !in_check && !is_tactical && depth <= 5 && alpha < MATE_VALUE - 100) {
            int lmp_threshold = (3 + (depth * depth)) / (improving ? 1 : 2);
            if (legal_moves_searched >= lmp_threshold) {
                continue;
            }
        }

        // --- FUTILITY PRUNING ---
        if (legal_moves_searched >= 1 && can_futility_prune && !is_tactical) {
            continue; 
        }

        // --- [TURBO NEW] SEE PRUNING (Κόβουμε χαμένες συλλήψεις σε ρηχά βάθη) ---
        if (!is_pv && !in_check && legal_moves_searched >= 1 && depth <= 6 && !is_promotion && alpha < MATE_VALUE - 100) {
            int see_threshold = capture ? (-80 * depth) : (-40 * depth * depth);
            if (!see_ge(board, mv, see_threshold)) {
                continue;
            }
        }

        // --- [TURBO 4] HISTORY LEAF PRUNING ---
        if (!is_pv && !in_check && !is_tactical && depth <= 3 && legal_moves_searched >= 3) {
            if (HISTORY[mv.from().index()][mv.to().index()] < -800 * depth) {
                continue;
            }
        }

        board.makeMove(mv);
        legal_moves_searched++;

        if (!capture && quiets_count < 64) {
            quiets_tried[quiets_count++] = mv;
        }

        // Check Extension + One-Reply Extension
        int extension = ((board.inCheck() || (in_check && moves.size() == 1)) && ply < 32) ? 1 : 0;
        int new_depth = depth - 1 + extension;
        chess::Move sub_best_move = chess::Move::NO_MOVE;

        try {
            if (legal_moves_searched == 1) {
                score = -alphabeta(-beta, -alpha, new_depth, board, ply + 1, sub_best_move);
            } else {
                // --- [TURBO 5] ΥΠΕΡ-ΕΝΙΣΧΥΜΕΝΟ LMR ---
                if (legal_moves_searched >= 2 && depth >= 3 && !capture && !in_check && !attacks_enemy_king && extension == 0 && alpha < MATE_VALUE - 100) {
                    int d_idx = (depth < 64) ? depth : 63;
                    int m_idx = (legal_moves_searched < 64) ? legal_moves_searched : 63;
                    
                    int reduction = LMR_TABLE[d_idx][m_idx];
                    if (!is_pv) reduction++;
                    if (!improving) reduction++;
                    if (HISTORY[mv.from().index()][mv.to().index()] < 0) reduction++;

                    int lmr_depth = new_depth - reduction;
                    if (lmr_depth < 1) lmr_depth = 1;
                    
                    score = -alphabeta(-alpha - 1, -alpha, lmr_depth, board, ply + 1, sub_best_move);

                    // Deeper / Shallower search ανάλογα με το πόσο πολύ πέρασε το alpha
                    if (score > alpha) {
                        bool do_deeper = (score > alpha + 75);
                        bool do_shallower = (score < alpha + 15);
                        int re_depth = new_depth + (do_deeper ? 1 : 0) - (do_shallower ? 1 : 0);
                        if (re_depth < 1) re_depth = 1;

                        score = -alphabeta(-alpha - 1, -alpha, re_depth, board, ply + 1, sub_best_move);
                    }
                } else {
                    score = -alphabeta(-alpha - 1, -alpha, new_depth, board, ply + 1, sub_best_move);
                }

                if (score > alpha && score < beta) {
                    score = -alphabeta(-beta, -alpha, new_depth, board, ply + 1, sub_best_move);
                }
            }
        } 
        catch (const SearchInterruptException&) {
            board.unmakeMove(mv);
            throw;
        }
        board.unmakeMove(mv);

        if (score > best_score) {
            best_score = score;
            local_best_move = mv;
        }

        // --- BETA CUTOFF ---
        if (score >= beta) {
            if (ply == 0) { 
                best_move = mv; 
                was_tt_move = false; 
            }

            if (!capture && ply < 64) {
                uint16_t mv_raw = mv.move();
                if (KILLERS[ply][0] != mv_raw) {
                    KILLERS[ply][1] = KILLERS[ply][0]; 
                    KILLERS[ply][0] = mv_raw;          
                }
                
                int bonus = depth * depth;
                int from = mv.from().index();
                int to = mv.to().index();
                HISTORY[from][to] += bonus - (HISTORY[from][to] * std::abs(bonus)) / 16384;

                for (int q = 0; q < quiets_count - 1; q++) {
                    int q_from = quiets_tried[q].from().index();
                    int q_to   = quiets_tried[q].to().index();
                    HISTORY[q_from][q_to] += -bonus - (HISTORY[q_from][q_to] * std::abs(bonus)) / 16384;
                }
            }

            if (!main_tt_table[tt_index].valid || depth >= main_tt_table[tt_index].depth) {
                MainTTEntry entry;
                entry.hash = current_hash;
                entry.depth = depth;
                
                if (score > MATE_VALUE - 100)       entry.score = score + ply;
                else if (score < -MATE_VALUE + 100) entry.score = score - ply;
                else                                entry.score = score;

                entry.best_move = mv;
                entry.flag = 2;
                entry.valid = true;
                main_tt_table[tt_index] = entry;
            }

            return score;
        }
        
        // --- ALPHA UPDATE ---
        if (score > alpha) {
            alpha = score;
            if (ply < 128) {
                PV_TABLE[ply][ply] = mv;
                int next_len = (ply + 1 < 128) ? PV_LENGTH[ply + 1] : ply + 1;
                for (int next_ply = ply + 1; next_ply < next_len && next_ply < 128; ++next_ply) {
                    PV_TABLE[ply][next_ply] = PV_TABLE[ply + 1][next_ply];
                }
                PV_LENGTH[ply] = next_len;
            }
            if (ply == 0) {
                best_move = mv;
                was_tt_move = false;
            }
        }
    }
    
    if (legal_moves_searched == 0) {
        if (in_check) return -MATE_VALUE + ply;
        return 0;
    }
    
    // --- ΑΠΟΘΗΚΕΥΣΗ ΣΤΟ ΤΤ ΠΡΙΝ ΤΗΝ ΕΠΙΣΤΡΟΦΗ ---
    if (!main_tt_table[tt_index].valid || depth >= main_tt_table[tt_index].depth || best_score > alpha_orig) {
        MainTTEntry entry;
        entry.hash = current_hash;
        entry.depth = depth;
        entry.valid = true;
        entry.best_move = local_best_move;

        if (best_score > MATE_VALUE - 100)       entry.score = best_score + ply;
        else if (best_score < -MATE_VALUE + 100) entry.score = best_score - ply;
        else                                     entry.score = best_score;

        entry.flag = (best_score <= alpha_orig) ? 1 : 0;
        main_tt_table[tt_index] = entry;
    }

    return best_score;
}


// --- Core Recursive Mate Finder ---
pair<bool, Tree> has_forced_mate(Board& board, int depth, int total_depth, const string& mode, int ply) {
    NODES++;
    Movelist moves;
    movegen::legalmoves(moves, board);
    if (board.inCheck() && moves.size() == 0) return make_pair(true, Tree());
    if (depth <= 0 || (!board.inCheck() && moves.size() == 0)) return make_pair(false, Tree());

    TTKey key = {board.hash(), depth, board.sideToMove()}; 
    if (TT.count(key)) {
        TTEntry& entry = TT[key];
        if (entry.depth >= depth) return make_pair(entry.ok, entry.tree);
    }

    if (mode == "quiet" && ply == 0) {
        Movelist quiet_moves;
        for (size_t i = 0; i < moves.size(); ++i) {
            if (is_quiet(board, moves[i])) quiet_moves.add(moves[i]); 
        }
        moves = quiet_moves;
        if (moves.size() == 0) return make_pair(false, Tree());
    }

    string tt_best_uci = TT.count(key) ? TT[key].best_move_uci : "";
    vector<Move> ordered_moves = order_moves(board, moves, tt_best_uci, ply);
    bool is_or_node = (board.sideToMove() == ROOT_SIDE);

    if (is_or_node) {
        for (size_t i = 0; i < ordered_moves.size(); ++i) {
            Move mv = ordered_moves[i];
            board.makeMove(mv);
            pair<bool, Tree> result = has_forced_mate(board, depth - 1, total_depth, mode, ply + 1);
            board.unmakeMove(mv);

            if (result.first) {
                string best_uci = uci::moveToUci(mv);
// 1. Μετατρέπουμε το uci string σε αντικείμενο κίνησης της βιβλιοθήκης σας
chess::Move parsed_mv = chess::uci::uciToMove(board, best_uci);

// 2. Παίρνουμε τα indexes των τετραγώνων και το raw ID της κίνησης
int from_sq = parsed_mv.from().index();
int to_sq   = parsed_mv.to().index();
uint16_t mv_raw = parsed_mv.move();

// 3. Αποθήκευση Killer (Αριθμητικά)
if (ply < 64) {
    if (KILLERS[ply][0] != mv_raw) {
        KILLERS[ply][1] = KILLERS[ply][0];
        KILLERS[ply][0] = mv_raw;
    }
}

// 4. Αποθήκευση History Bonus (Αριθμητικά)
HISTORY[from_sq][to_sq] += 1 + depth;

                Tree tree;
                TreePtr node = make_shared<Node>();
                node->move = mv;
                node->children = result.second;
                tree.push_back(node);
                TT[key] = {depth, true, tree, best_uci, 0, 0};
                return make_pair(true, tree);
            } else {
                string best_uci = uci::moveToUci(mv);
chess::Move penalty_mv1 = chess::uci::uciToMove(board, best_uci);
HISTORY[penalty_mv1.from().index()][penalty_mv1.to().index()] -= 1;

            }
        }
        TT[key] = {depth, false, Tree(), "", 0, 0};
        return make_pair(false, Tree());
    } else {
        Tree full_tree;
        for (size_t i = 0; i < ordered_moves.size(); ++i) {
            Move mv = ordered_moves[i];
            board.makeMove(mv);
            pair<bool, Tree> result = has_forced_mate(board, depth - 1, total_depth, mode, ply + 1);
            board.unmakeMove(mv);

            if (!result.first) {
                TT[key] = {depth, false, Tree(), uci::moveToUci(mv), 0, 0};
                return make_pair(false, Tree());
            } else {
                TreePtr node = make_shared<Node>();
                node->move = mv;
                node->children = result.second;
                full_tree.push_back(node);
                string best_uci = uci::moveToUci(mv);
chess::Move penalty_mv2 = chess::uci::uciToMove(board, best_uci);
HISTORY[penalty_mv2.from().index()][penalty_mv2.to().index()] -= 1;

            }
        }
        TT[key] = {depth, true, full_tree, "", 0, 0};
        return make_pair(true, full_tree);
    }
}
// --- Print Solution Tree ---
void print_tree(Board& board, const Tree& tree, string current_line = "") {
    if (tree.empty()) {
        cout << current_line << " -> Ματ!\n";
        return;
    }

    for (size_t i = 0; i < tree.size(); ++i) {
        TreePtr node = tree[i];
        Move move = node->move;
        string san = uci::moveToSan(board, move);
        string move_str;

        if (board.sideToMove() == Color::WHITE) {
            move_str = to_string(board.fullMoveNumber()) + ". " + san;
        } else {
            if (current_line.empty()) {
                move_str = to_string(board.fullMoveNumber()) + "... " + san;
            } else {
                move_str = san;
            }
        }

        string next_line = current_line + " " + move_str;
        board.makeMove(move);
        print_tree(board, node->children, next_line);
        board.unmakeMove(move);
    }
}

// Δομή που αναπαριστά μια εγγραφή (entry) 16-bit στο PolyGlot βιβλίο
struct PolyglotEntry {
    uint64_t key;
    uint16_t move;
    uint16_t weight;
    uint32_t learn;
};

// Συνάρτηση αλλαγής Endianness (το PolyGlot αποθηκεύει σε Big Endian, η C++ θέλει Little Endian)
uint64_t flip_endian_64(uint64_t val) {
    return ((val << 56) & 0xFF00000000000000ULL) | ((val << 40) & 0x00FF000000000000ULL) |
           ((val << 24) & 0x0000FF0000000000ULL) | ((val << 8)  & 0x000000FF00000000ULL) |
           ((val >> 8)  & 0x00000000FF000000ULL) | ((val >> 24) & 0x0000000000FF0000ULL) |
           ((val >> 40) & 0x000000000000FF00ULL) | ((val >> 56) & 0x00000000000000FFULL);
}

uint16_t flip_endian_16(uint16_t val) {
    return (val << 8) | (val >> 8);
}

// Η συνάρτηση που καλείται από την interactive_gameplay
Move get_book_move(Board& board, const std::vector<Move>& game_history) {
    // 1. Άνοιγμα του αρχείου don.bin από το σωστό path
    std::ifstream file("/storage/emulated/0/don.bin", std::ios::binary);
    if (!file.is_open()) return Move::NO_MOVE; // Αν δεν βρει το αρχείο, συνεχίζει κανονικά

    // 2. Παίρνουμε το PolyGlot Hash της τρέχουσας θέσης από την chess.hpp
    uint64_t target_key = board.hash(); 

    // 3. Binary Search στο αρχείο για να βρούμε το key
    file.seekg(0, std::ios::end);
    long long file_size = file.tellg();
    long long num_entries = file_size / 16;

    long long low = 0;
    long long high = num_entries - 1;
    long long found_index = -1;

    while (low <= high) {
        long long mid = low + (high - low) / 2;
        file.seekg(mid * 16, std::ios::beg);

        uint64_t entry_key;
        file.read(reinterpret_cast<char*>(&entry_key), 8);
        entry_key = flip_endian_64(entry_key);

        if (entry_key == target_key) {
            found_index = mid;
            break;
        } else if (entry_key < target_key) {
            low = mid + 1;
        } else {
            high = mid - 1;
        }
    }

    if (found_index == -1) return Move::NO_MOVE; // Η θέση δεν υπάρχει στο βιβλίο

    // 4. Πηγαίνουμε στην πρώτη εγγραφή που έχει αυτό το key
    while (found_index > 0) {
        file.seekg((found_index - 1) * 16, std::ios::beg);
        uint64_t entry_key;
        file.read(reinterpret_cast<char*>(&entry_key), 8);
        if (flip_endian_64(entry_key) != target_key) break;
        found_index--;
    }

    // 5. Διαβάζουμε όλες τις διαθέσιμες κινήσεις (entries) για αυτήν τη θέση
    std::vector<PolyglotEntry> book_entries;
    int total_weight = 0;

    file.seekg(found_index * 16, std::ios::beg);
    while (found_index < num_entries) {
        PolyglotEntry raw_entry;
        file.read(reinterpret_cast<char*>(&raw_entry.key), 8);
        file.read(reinterpret_cast<char*>(&raw_entry.move), 2);
        file.read(reinterpret_cast<char*>(&raw_entry.weight), 2);
        file.read(reinterpret_cast<char*>(&raw_entry.learn), 4);

        raw_entry.key = flip_endian_64(raw_entry.key);
        if (raw_entry.key != target_key) break; // Τελείωσαν οι κινήσεις για αυτήν τη θέση

        raw_entry.move = flip_endian_16(raw_entry.move);
        raw_entry.weight = flip_endian_16(raw_entry.weight);

        // Αποκωδικοποίηση της κίνησης από το PolyGlot format στο Move της chess.hpp
        int from_idx = (raw_entry.move >> 6) & 0x3F;
        int to_idx = raw_entry.move & 0x3F;
        int promo_idx = (raw_entry.move >> 12) & 7;

        Square from_sq = Square(from_idx);
        Square to_sq = Square(to_idx);
        
        // ΔΙΟΡΘΩΣΗ: Δημιουργία κίνησης σύμφωνα με το API της chess.hpp
        Move cpp_move;
        if (promo_idx > 0) {
            // Αντιστοίχιση κομματιού προαγωγής: 1=Knight, 2=Bishop, 3=Rook, 4=Queen
            PieceType promo_piece = PieceType::QUEEN;
            if (promo_idx == 1) promo_piece = PieceType::KNIGHT;
            else if (promo_idx == 2) promo_piece = PieceType::BISHOP;
            else if (promo_idx == 3) promo_piece = PieceType::ROOK;
            
            cpp_move = Move::make(from_sq, to_sq, promo_piece);
        } else {
            cpp_move = Move::make(from_sq, to_sq);
        }
        
        // Έλεγχος νομιμότητας
        Movelist legal_moves;
        movegen::legalmoves(legal_moves, board);
        bool is_legal = false;
        for (size_t k = 0; k < legal_moves.size(); k++) {
            if (legal_moves[k] == cpp_move) {
                is_legal = true;
                break;
            }
        }

        if (is_legal) {
            book_entries.push_back(raw_entry);
            total_weight += raw_entry.weight;
        }
        found_index++;
    }

    if (book_entries.empty() || total_weight == 0) return Move::NO_MOVE;

    // 6. ΔΙΟΡΘΩΣΗ: Τυχαία επιλογή κίνησης με χρήση standard μεθόδων που υποστηρίζει το Cxxdroid
    static std::mt19937 rng(std::random_device{}());
    std::uniform_int_distribution<int> dist(0, total_weight - 1);
    int r = dist(rng);
    int upto = 0;

    for (const auto& entry : book_entries) {
        upto += entry.weight;
        if (upto > r) {
            int from_idx = (entry.move >> 6) & 0x3F;
            int to_idx = entry.move & 0x3F;
            int promo_idx = (entry.move >> 12) & 7;

            if (promo_idx > 0) {
                PieceType promo_piece = PieceType::QUEEN;
                if (promo_idx == 1) promo_piece = PieceType::KNIGHT;
                else if (promo_idx == 2) promo_piece = PieceType::BISHOP;
                else if (promo_idx == 3) promo_piece = PieceType::ROOK;
                
                return Move::make(Square(from_idx), Square(to_idx), promo_piece);
            } else {
                return Move::make(Square(from_idx), Square(to_idx));
            }
        }
    }

    return Move::NO_MOVE;
}


bool check_draw(const Board& board) {
    if (board.isRepetition()) return true;
    return false;
}

// Εκτύπωση Σκακιέρας (Fidelity Relief με ANSI Colors)
void print_board_fidelity_relief(const Board& board) {
    const string BG_LIGHT = "\033[48;5;252m"; 
    const string BG_DARK = "\033[48;5;22m";   
    const string BG_LIGHT_WITH_WHITE_PIECE = "\033[48;5;250m";
    const string RESET = "\033[0m";

    const string pieces_unicode[2][6] = {
        {"♙", "♘", "♗", "♖", "♕", "♔"}, // White
        {"♟", "♞", "♝", "♜", "♛", "♚"}  // Black
    };


    const string FG_LIGHT_ON_LIGHT = "\033[38;5;232m";
    const string FG_LIGHT_ON_DARK = "\033[38;5;255m";
    const string FG_DARK = "\033[38;5;232m";

    cout << "\n a b c d e f g h\n";
    cout << " ─────────────────\n";

    for (int rank = 7; rank >= 0; --rank) {
        cout << rank + 1 << " │";
        for (int file = 0; file < 8; ++file) {
            int sq_idx = rank * 8 + file;
            Square sq(sq_idx);
            Piece piece = board.at(sq);
            
            bool is_light = (rank + file + 1) % 2 == 0;
            string bg = is_light ? BG_LIGHT : BG_DARK;
            if (piece != Piece::NONE && piece.color() == Color::WHITE && is_light) {
                bg = BG_LIGHT_WITH_WHITE_PIECE;
            }

            string symbol = " ";
            string fg = "";

            if (piece != Piece::NONE) {
                int c_idx = (piece.color() == Color::WHITE) ? 0 : 1;
                int t_idx = static_cast<int>(piece.type());
                if (t_idx >= 0 && t_idx < 6) {
                    symbol = pieces_unicode[c_idx][t_idx];
                }

                if (piece.color() == Color::WHITE) {
                    fg = !is_light ? FG_LIGHT_ON_DARK : FG_LIGHT_ON_LIGHT;
                } else {
                    fg = FG_DARK;
                }
            }
            cout << bg << fg << symbol << " " << RESET;
        }
        cout << "│ " << rank + 1 << "\n";
    }
    cout << " ─────────────────\n";
    cout << " a b c d e f g h\n\n";
}

void reset_engine() {
std::memset(KILLERS, 0, sizeof(KILLERS));
std::memset(HISTORY, 0, sizeof(HISTORY));

    TT.clear();
    cout << "\033[33m>> Engine reset έγινε.\033[0m\n";
}

void lazy_smp_worker(int thread_id, bool is_master, chess::Board board, int initial_guess, 
                     long long START_TIME_MS, long long MAX_TIME_MS, 
                     std::atomic<chess::Move>& shared_best_move, std::atomic<int>& shared_best_score) {
    int depth = 1;
    int first_guess = initial_guess;

    while (!ai_interrupt_flag.load(std::memory_order_relaxed)) {
        // Μόνο αν κληθεί ως master ελέγχει τον χρόνο (στο UCI το ελέγχει η uci_go)
        if (is_master) {
            auto current_time = std::chrono::steady_clock::now();
            auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(current_time.time_since_epoch()).count() - START_TIME_MS;
            if (elapsed_ms >= (MAX_TIME_MS - 200)) { 
                ai_interrupt_flag.store(true); 
                break; 
            }
        }

        // LAZY SMP ΑΣΥΜΜΕΤΡΙΑ: Διαφορετικά βάθη για να γεμίζει το Transposition Table (TT)
        int target_depth = is_master ? depth : depth + (thread_id % 2);
        chess::Move current_best = chess::Move::NO_MOVE;
        int g = first_guess;
        int upper_bound = INF, lower_bound = -INF, cycles = 0;
        bool mtd_failed = false;

        try {
            while (lower_bound < upper_bound && !ai_interrupt_flag.load(std::memory_order_relaxed)) {
                int beta = (g == lower_bound) ? g + 1 : g;
                int score = alphabeta(beta - 1, beta, target_depth, board, 0, current_best);
                
                if (score < beta) { 
                    upper_bound = score; 
                } 
                else {
                    lower_bound = score;
                    if (current_best != chess::Move::NO_MOVE) {
                        shared_best_move.store(current_best, std::memory_order_relaxed);
                    }
                }
                g = score;
                if (++cycles > 15) { mtd_failed = true; break; }
            }
            
            // Fallback αν το MTD(f) αποτύχει (κλασικό Alpha-Beta)
            if (mtd_failed && !ai_interrupt_flag.load(std::memory_order_relaxed)) {
                g = alphabeta(-INF, INF, target_depth, board, 0, current_best);
                if (current_best != chess::Move::NO_MOVE) {
                    shared_best_move.store(current_best, std::memory_order_relaxed);
                }
            }
            
            if (!ai_interrupt_flag.load(std::memory_order_relaxed)) {
                if (is_master || g > shared_best_score.load(std::memory_order_relaxed)) {
                    shared_best_score.store(g, std::memory_order_relaxed);
                }
                first_guess = g;
            }

            // Μόνο ο Master τυπώνει στην οθόνη (στο local mode)
            if (is_master && !ai_interrupt_flag.load(std::memory_order_relaxed)) {
                chess::Move master_move = shared_best_move.load(std::memory_order_relaxed);
                string move_san = (master_move != chess::Move::NO_MOVE) ? uci::moveToSan(board, master_move) : "???";
                string move_uci = (master_move != chess::Move::NO_MOVE) ? uci::moveToUci(master_move) : "???";
                
                cout << "\r\033[36m[Depth " << target_depth << "] Best: " << move_san << " (" << move_uci << ")";
                
                int current_score = shared_best_score.load(std::memory_order_relaxed);
                if (current_score > MATE_VALUE - 100) cout << " | Eval: m" << (MATE_VALUE - current_score + 1) / 2;
                else if (current_score < -MATE_VALUE + 100) cout << " | Eval: -m" << (MATE_VALUE + current_score + 1) / 2;
                else cout << " | Eval: " << std::fixed << std::setprecision(2) << (current_score / 100.0);
                
                cout << " | Nodes: " << NODES << "\033[0m" << flush;
            }
            
            // ΜΟΝΟ αν είναι master σταματάει στο ματ — οι helpers (UCI) περιμένουν το Master!
            if (is_master && std::abs(g) >= MATE_VALUE - 100) { 
                ai_interrupt_flag.store(true); 
                break; 
            }

            depth++;
            if (depth > 100) break;
            
        } catch (...) { 
            // Αν διακοπεί ένα helper thread, απλώς τερματίζει το ίδιο χωρίς να ρίξει το ai_interrupt_flag του Master!
            if (is_master) ai_interrupt_flag.store(true);
            break; 
        }
    }
}


void interactive_gameplay() {
    // =========================================================================
    // ΟΡΙΣΜΟΙ ΚΑΙ ΔΟΜΕΣ ΧΡΟΝΟΥ (TOΠΟΘΕΤΗΜΕΝΑ ΜΕΣΑ ΣΤΗ ΣΥΝΑΡΤΗΣΗ ΓΙΑ ΑΣΦΑΛΕΙΑ)
    // =========================================================================
    enum GameLevelLocal {
        BLITZ_5MIN,        
        BLITZ_10MIN,       
        TOURNAMENT_30MIN,  
        CLASSIC_TOURNAMENT, 
        FIXED_TIME         
    };

    struct TimeControlLocal {
        GameLevelLocal level;
        long long ai_time_left_ms;  
        int moves_played;           
        long long fixed_time_ms;    
        bool time_control_passed;   
    };

    static TimeControlLocal ai_clock = { FIXED_TIME, 0, 0, 0, false };

    // 🎯 Ο ΝΕΟΣ ΕΠΑΓΓΕΛΜΑΤΙΚΟΣ ΤΑΚΤΙΚΟΣ TIME MANAGER (ΒΑΣΕΙ ΚΟΨΙΜΑΤΩΝ)
    auto calculate_dynamic_move_time_local = [](chess::Board& b, int score_change) -> long long {
        if (ai_clock.level == FIXED_TIME) {
            return ai_clock.fixed_time_ms;
        }

        ai_clock.moves_played++;
        long long base_time_ms = 0;

        // ΕΛΕΓΧΟΣ 40ης ΚΙΝΗΣΗΣ: Προσθήκη χρόνου (+60 λεπτά)
        // Διόρθωση: Ο έλεγχος γίνεται στην 40η κίνηση (αφού αυξήθηκε το moves_played)
        if (ai_clock.level == CLASSIC_TOURNAMENT && ai_clock.moves_played == 40 && !ai_clock.time_control_passed) {
            ai_clock.ai_time_left_ms += 60LL * 60LL * 1000LL; 
            ai_clock.time_control_passed = true;
            cout << "\n\033[1;33m[Time Control Passed] Προστέθηκαν +60 λεπτά στο ρολόι του AI!\033[0m\n";
        }

        if (ai_clock.level == CLASSIC_TOURNAMENT) {
            if (ai_clock.moves_played <= 40) {
                int moves_left_to_control = 40 - ai_clock.moves_played + 1;
                if (moves_left_to_control < 3) moves_left_to_control = 3; 
                base_time_ms = ai_clock.ai_time_left_ms / moves_left_to_control;
            } else {
                base_time_ms = ai_clock.ai_time_left_ms / 30;
            }
        } else {
            int estimated_moves_left = std::max(10, 40 - (ai_clock.moves_played / 2));
            base_time_ms = ai_clock.ai_time_left_ms / estimated_moves_left;
        }

        // ΜΕΤΡΗΣΗ ΤΑΚΤΙΚΗΣ ΕΝΤΑΣΗΣ (ΠΟΣΑ ΚΟΨΙΜΑΤΑ ΥΠΑΡΧΟΥΝ ΣΤΗ ΘΕΣΗ)
        chess::Movelist moves_eval;
        chess::movegen::legalmoves<chess::movegen::MoveGenType::ALL>(moves_eval, b);
        
        if (moves_eval.size() == 1) {
            return 600; // Easy Move Protection: Ακαριαία κίνηση αν υπάρχει μόνο 1 επιλογή!
        }

        int capture_count = 0;
        for (size_t i = 0; i < moves_eval.size(); ++i) {
            if (b.isCapture(moves_eval[i])) {
                capture_count++;
            }
        }

        // ⚡ ΔΥΝΑΜΙΚΟΣ ΠΟΛΛΑΠΛΑΣΙΑΣΜΟΣ ΒΑΣΕΙ ΚΟΨΙΜΑΤΩΝ
        if (capture_count >= 5) {
            base_time_ms = base_time_ms * 2.5;
        } 
        else if (capture_count >= 2) {
            base_time_ms = base_time_ms * 1.4;
        } 
        else {
            base_time_ms = base_time_ms * 0.75;
        }

        // Panic Time Buffer (Αν το Eval έπεσε στην προηγούμενη κίνηση)
        if (score_change < -50) {
            base_time_ms = base_time_ms * 1.5; 
        }

        // =========================================================================
        // 🚨 EMERGENCY TIME BUFFER (ΑΠΟΛΥΤΗ ΠΟΣΤΑΣΙΑ ΓΙΑ ΤΑ 2 ΔΕΥΤΕΡΟΛΕΠΤΑ)
        // =========================================================================
        // Αν ο συνολικός χρόνος που απομένει είναι κάτω από 2500ms (2.5 δευτερόλεπτα):
        if (ai_clock.ai_time_left_ms <= 2500) {
            // Αν έχουμε έστω και λίγο χρόνο, δίνουμε 200ms για να κάνει ένα ρηχό 
            // αλλά λογικό ψάξιμο (όχι τυχαία κίνηση), αλλιώς παίζει σε 50ms για τη σημαία.
            return (ai_clock.ai_time_left_ms > 400) ? 200 : 50;
        }

        // Περιορισμός μέγιστου χρόνου ανά κίνηση (όχι πάνω από το 1/4 του εναπομείναντος)
        long long absolute_max = ai_clock.ai_time_left_ms / 4; 
        if (base_time_ms > absolute_max) base_time_ms = absolute_max;

        // Διόρθωση: Μην αναγκάζεις το AI να σπαταλάει 1 full δευτερόλεπτο αν ο 
        // συνολικός χρόνος είναι ήδη οριακός (π.χ. κάτω από 4 δευτερόλεπτα).
        if (base_time_ms < 800 && ai_clock.ai_time_left_ms > 4000) {
            base_time_ms = 800;
        }

        return base_time_ms;
    };


    // =========================================================================
    // =========================================================================
    // ΜΕΡΟΣ 1: Don Zouάν Chess AI Interactive (Αρχική παραμετροποίηση)
    // =========================================================================
    cout << "\033[1;32m=== Monte Cristo Chess AI  ===\033[0m\n";
    cout << "\033[36mΔώσε αρχικό FEN ή άφησέ το κενό για default:\033[0m ";
    string fen_input;
    cin.ignore();
    getline(cin, fen_input);

    chess::Board board = fen_input.empty() ? chess::Board("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1") : chess::Board(fen_input);
    
    std::vector<chess::Move> game_history;

    cout << "\033[36mAI παίζει με ποιο χρώμα; (w=Λευκά, b=Μαύρα):\033[0m ";
    string ai_side_input;
    cin >> ai_side_input;
    chess::Color ai_side = (ai_side_input == "w") ? chess::Color::WHITE : chess::Color::BLACK;

    cout << "\n\033[1;32m=== ΕΠΙΛΟΓΗ ΕΠΙΠΕΔΟΥ ΧΡΟΝΟΥ ===\033[0m\n";
    cout << "1. Blitz 5 Λεπτά\n";
    cout << "2. Blitz 10 Λεπτά\n";
    cout << "3. Tournament 30 Λεπτά\n";
    cout << "4. Classic Tournament (2 Ώρες / 40 Κινήσεις - Όπως το Millennium)\n";
    cout << "5. Σταθερός Χρόνος ανά Κίνηση (Fixed Time)\n";
    cout << "\033[36mΕπιλογή επιπέδου (1-5):\033[0m ";
    int tc_choice;
    cin >> tc_choice;

    ai_clock.moves_played = 0;
    ai_clock.time_control_passed = false;

    if (tc_choice == 1) {
        ai_clock.level = BLITZ_5MIN;
        ai_clock.ai_time_left_ms = 5LL * 60LL * 1000LL;
    } else if (tc_choice == 2) {
        ai_clock.level = BLITZ_10MIN;
        ai_clock.ai_time_left_ms = 10LL * 60LL * 1000LL;
    } else if (tc_choice == 3) {
        ai_clock.level = TOURNAMENT_30MIN;
        ai_clock.ai_time_left_ms = 30LL * 60LL * 1000LL;
    } else if (tc_choice == 4) {
        ai_clock.level = CLASSIC_TOURNAMENT;
        ai_clock.ai_time_left_ms = 120LL * 60LL * 1000LL; 
    } else {
        ai_clock.level = FIXED_TIME;
        cout << "\033[36mΔώσε δευτερόλεπτα σκέψης ανά κίνηση (π.χ. 5):\033[0m ";
        int secs;
        cin >> secs;
        ai_clock.fixed_time_ms = secs * 1000LL; 
    }

    int move_number = board.fullMoveNumber();
    int previous_ai_score = 0;

    while (true) {
        chess::Movelist moves;
        chess::movegen::legalmoves(moves, board);
        if (moves.size() == 0) break; 

        cout << "\n\033[1;32mΤρέχουσα θέση (Fidelity Relief):\033[0m\n";
        print_board_fidelity_relief(board);
        cout << "\n\033[1;32m----------------------------\033[0m\n";

        if (check_draw(board)) {
            cout << "\033[36m>> Ισοπαλία αναγνωρίστηκε.\033[0m\n";
            break;
        }

        if (board.sideToMove() == ai_side) {
            if (moves.size() == 1) {
                chess::Move only_move = moves.front();
                string san = uci::moveToSan(board, only_move);
                string uci_str = uci::moveToUci(only_move);
                string prefix = (board.sideToMove() == chess::Color::WHITE) ? to_string(move_number) + "." : to_string(move_number) + "...";
                cout << "\033[1;32m" << prefix << " " << san << " (" << uci_str << ") (AI μόνο κίνηση)\033[0m\n";
                
                game_history.push_back(only_move); 
                board.makeMove(only_move);
                if (board.sideToMove() == chess::Color::WHITE) move_number++;
                continue;
            }

            chess::Move book_move = get_book_move(board, game_history);

            if (book_move != chess::Move::NO_MOVE) {
                string san = uci::moveToSan(board, book_move);
                string uci_str = uci::moveToUci(book_move);
                string prefix = (board.sideToMove() == chess::Color::WHITE) ? to_string(move_number) + "." : to_string(move_number) + "...";
                cout << "\033[1;32m" << prefix << " " << san << " (" << uci_str << ") (AI από book)\033[0m\n";
                
                game_history.push_back(book_move); 
                board.makeMove(book_move);
                if (board.sideToMove() == chess::Color::WHITE) move_number++;
                continue;
            }

            // Προετοιμασία δυναμικού χρόνου σκέψης
            int score_change = 0; 
            MAX_SEARCH_TIME_MS = calculate_dynamic_move_time_local(board, score_change); 

            cout << "\033[1;32mΣκέψη AI... (Πάτα ENTER για άμεση κίνηση)\033[0m\n" << flush;
            ai_interrupt_flag = false;
            
            cin.clear();
            cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');

            std::thread input_thread([]() {
                string dummy;
                getline(cin, dummy); 
                ai_interrupt_flag = true; 
            });

            NODES = 0;
            start_time = std::chrono::steady_clock::now(); 
// [Η συνέχεια στο Μέρος 2...]
            chess::Move best_move_full = chess::Move::NO_MOVE;
            int best_score_full = 0;
            int depth = 1;
            int first_guess = previous_ai_score; // Ξεκινάμε από το σκορ της προηγούμενης κίνησης για ταχύτερη σύγκλιση

            // --- ΑΣΦΑΛΕΙΑ: Ορισμός της πρώτης νόμιμης κίνησης ως default fallback εξ αρχής για το Depth 1
            if (!moves.empty()) {
                best_move_full = moves.front();
            }

            // --- ΕΝΕΡΓΟΠΟΙΗΣΗ 4 ΠΥΡΗΝΩΝ (LAZY SMP HELPERS) ---
            ai_interrupt_flag = false;
            std::atomic<chess::Move> shared_best_move(chess::Move::NO_MOVE);
            std::atomic<int> shared_best_score(first_guess);
            std::vector<std::thread> helpers;

            // Ξεκινάμε 3 Helper Threads (id 1, 2, 3) που τρέχουν την lazy_smp_worker στο παρασκήνιο
            for (int id = 1; id <= 0; ++id) {
                helpers.push_back(std::thread(
                    lazy_smp_worker, 
                    id, 
                    false, // is_master = false
                    board, 
                    first_guess, 
                    std::chrono::duration_cast<std::chrono::milliseconds>(start_time.time_since_epoch()).count(), 
                    MAX_SEARCH_TIME_MS, 
                    std::ref(shared_best_move), 
                    std::ref(shared_best_score)
                ));
            }

            // --- ITERATIVE DEEPENING LOOP ΜΕ ASPIRATION WINDOWS (MASTER THREAD) ---
            while (true) {
                auto current_time = std::chrono::steady_clock::now();
                auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(current_time - start_time).count();
                
                // Αφήνουμε 15ms περιθώριο για ασφαλές κλείσιμο των threads (αντί για 200ms)
                if (elapsed_ms >= (MAX_SEARCH_TIME_MS - 15)) {
                    ai_interrupt_flag = true;
                    break;
                }

                chess::Move current_best = chess::Move::NO_MOVE;

                try {
                    // --- ASPIRATION WINDOWS (Αντικατάσταση του MTD+ για 3x ταχύτερο βάθος) ---
                    int alpha = -INF;
                    int beta  =  INF;
                    int delta =  35; // Αρχικό παράθυρο +/- 0.35 πιόνια

                    // Από το Depth 4 και πάνω χρησιμοποιούμε στενό παράθυρο γύρω από το προηγούμενο σκορ
                    if (depth >= 4 && abs(first_guess) < MATE_VALUE - 200) {
                        alpha = std::max(-INF, first_guess - delta);
                        beta  = std::min( INF, first_guess + delta);
                    }

                    int score = 0;
                    while (true) {
                        score = alphabeta(alpha, beta, depth, board, 0, current_best);

                        if (ai_interrupt_flag.load()) break;

                        // Αν το σκορ έπεσε κάτω από το alpha (Fail-Low), ανοίγουμε προς τα κάτω
                        if (score <= alpha) {
                            beta = (alpha + beta) / 2;
                            alpha = std::max(-INF, alpha - delta);
                            delta += delta / 2;
                        }
                        // Αν το σκορ ξεπέρασε το beta (Fail-High), ανοίγουμε προς τα πάνω
                        else if (score >= beta) {
                            beta = std::min(INF, beta + delta);
                            delta += delta / 2;
                            if (current_best != chess::Move::NO_MOVE) {
                                best_move_full = current_best;
                                shared_best_move.store(best_move_full, std::memory_order_relaxed);
                            }
                        }
                        // Το σκορ βρέθηκε ακριβώς μέσα στο παράθυρο!
                        else {
                            break;
                        }
                    }

                    if (!ai_interrupt_flag.load()) {
                        // Αποθήκευση αποτελεσμάτων βάθους
                        if (current_best != chess::Move::NO_MOVE) {
                            best_move_full = current_best;
                            shared_best_move.store(best_move_full, std::memory_order_relaxed);
                        }
                        best_score_full = score;
                        shared_best_score.store(score, std::memory_order_relaxed);
                        first_guess = score; // Η επόμενη αρχική εκτίμηση (first guess)
                    }

                    // Εμφάνιση στατιστικών αναζήτησης στην κονσόλα σε πραγματικό χρόνο
                    chess::Move current_display_move = shared_best_move.load(std::memory_order_relaxed);
                    if (current_display_move == chess::Move::NO_MOVE) current_display_move = best_move_full;

                    string move_san = (current_display_move != chess::Move::NO_MOVE) ? uci::moveToSan(board, current_display_move) : "???";
                    string move_uci = (current_display_move != chess::Move::NO_MOVE) ? uci::moveToUci(current_display_move) : "???";
                    
cout << "\r\033[36m[Depth " << depth << "] Best: " << move_san;


                    int current_display_score = shared_best_score.load(std::memory_order_relaxed);
                    if (current_display_score > MATE_VALUE - 100) {
                        int plys = MATE_VALUE - current_display_score;
                        int moves_to_mate = (plys + 1) / 2;
                        cout << " | Eval: m" << moves_to_mate; 
                    } 
                    else if (current_display_score < -MATE_VALUE + 100) {
                        int plys = MATE_VALUE + current_display_score;
                        int moves_to_mate = (plys + 1) / 2;
                        cout << " | Eval: -m" << moves_to_mate; 
                    } 
                    else {
                        cout << " | Eval: " << fixed << setprecision(2) << (current_display_score / 100.0);
                    }

                    cout << " | Nodes: " << NODES << "\033[0m" << flush;

                    if (abs(best_score_full) >= MATE_VALUE - 100) {
                        ai_interrupt_flag = true;
                        break; 
                    }

                    depth++;
                    if (depth > 100) break; 

                } catch (const SearchInterruptException&) {
                    ai_interrupt_flag = true;
                    break; 
                }
            }

            // --- ΚΛΕΙΣΙΜΟ ΤΩΝ HELPERS ---
            ai_interrupt_flag = true; // Στέλνουμε σήμα διακοπής σε όλα τα threads
            for (auto& helper : helpers) {
                if (helper.joinable()) {
                    helper.join(); // Περιμένουμε να κλείσουν με ασφάλεια
                }
            }
            // Τελική ενημέρωση των μεταβλητών σας
            if (shared_best_move.load() != chess::Move::NO_MOVE) {
                best_move_full = shared_best_move.load();
            }
            best_score_full = shared_best_score.load();
            cout << endl;

            previous_ai_score = best_score_full; // Αποθήκευση για την επόμενη κίνηση

            // Ενημέρωση του εναπομείναντος χρόνου του AI
            auto search_end_time = std::chrono::steady_clock::now();
            long long time_spent_ms = std::chrono::duration_cast<std::chrono::milliseconds>(search_end_time - start_time).count();

            if (ai_clock.level != FIXED_TIME) {
                ai_clock.ai_time_left_ms -= time_spent_ms;
                if (ai_clock.ai_time_left_ms < 200) ai_clock.ai_time_left_ms = 200; 
            }

            if (ai_interrupt_flag) {
                input_thread.detach(); 
            } else {
                cout << "\n\033[33m[AI ολοκλήρωσε τη σκέψη. Πάτα ENTER για να συνεχίσεις...]\033[0m\n";
                if (input_thread.joinable()) {
                    input_thread.join();
                }
            }

            if (best_move_full != chess::Move::NO_MOVE) {
                string san = uci::moveToSan(board, best_move_full);
                string uci_str = uci::moveToUci(best_move_full);
                string prefix = (board.sideToMove() == chess::Color::WHITE) ? to_string(move_number) + "." : to_string(move_number) + "...";
                
                long long final_secs = ai_clock.ai_time_left_ms / 1000;
                long long f_min = final_secs / 60;
                long long f_sec = final_secs % 60;

cout << "\n\033[1;32m" << prefix << " AI παίζει: " << san << " (";

                
                if (best_score_full > MATE_VALUE - 100) {
                    cout << "m" << ((MATE_VALUE - best_score_full) + 1) / 2;
                } else if (best_score_full < -MATE_VALUE + 100) {
                    cout << "-m" << ((MATE_VALUE + best_score_full) + 1) / 2;
                } else {
                    cout << fixed << setprecision(2) << (best_score_full / 100.0);
                }
                
                if (ai_clock.level != FIXED_TIME) {
                    cout << ") [Ρολόι AI: " << setfill('0') << setw(2) << f_min << ":" 
                         << setfill('0') << setw(2) << f_sec << "]\033[0m\n";
                } else {
                    cout << ") [Σκέφτηκε: " << (time_spent_ms / 1000.0) << "s]\033[0m\n";
                }
                
                game_history.push_back(best_move_full); 
                board.makeMove(best_move_full);
                if (board.sideToMove() == chess::Color::WHITE) move_number++;
            } else {
                chess::Move fallback = moves.front(); 
                game_history.push_back(fallback); 
                board.makeMove(fallback);
                cout << "\n\033[31mAI: Fallback Move\033[0m\n";
            }
        } 
        else {
            cout << "\033[1;32m==> Η σειρά σου!\033[0m\n";
            cout << "\033[36mΗ κίνησή σου (e2e4 | undo):\033[0m ";
            string move_str;
            cin >> move_str;

            if (move_str == "undo") {
                if (game_history.size() >= 2) {
                    board.unmakeMove(game_history.back());
                    game_history.pop_back();

                    board.unmakeMove(game_history.back());
                    game_history.pop_back();

                    if (board.sideToMove() == chess::Color::BLACK) move_number--;
                    
                    if (ai_clock.level != FIXED_TIME && ai_clock.moves_played > 0) {
                        ai_clock.moves_played--;
                    }

                    cout << "\033[33m⏪ Έγινε αναίρεση των 2 τελευταίων κινήσεων!\033[0m\n";
                } else {
                    cout << "\033[31m❌ Δεν υπάρχουν αρκετές κινήσεις για αναίρεση.\033[0m\n";
                }
                continue;
            }

            chess::Move user_move = chess::Move::NO_MOVE;
            bool is_legal = false;

            for (size_t i = 0; i < moves.size(); ++i) {
                if (uci::moveToUci(moves[i]) == move_str) { 
                    user_move = moves[i];
                    is_legal = true;
                    break;
                }
            }

            if (is_legal && user_move != chess::Move::NO_MOVE) {
                game_history.push_back(user_move); 
                board.makeMove(user_move);
                if (board.sideToMove() == chess::Color::WHITE) move_number++;
            } else {
                cout << "\033[31mΜη νόμιμη κίνηση ή λάθος μορφή (δώσε π.χ. e2e4, e8g8).\033[0m\n";
            }
        }
    }

    print_board_fidelity_relief(board);
    cout << "\n\033[1;32m--- Τελικό Αποτέλεσμα ---\033[0m\n";
    if (board.inCheck()) {
        cout << "\033[1;36m>> ΜΑΤ!\033[0m\n";
    } else {
        cout << "\033[36m>> Το παιχνίδι έληξε (Ισοπαλία/Πατ).\033[0m\n";
    }
}



// --- Search Orchestration (Mate Finder) ---
Tree find_first_forced_move(const string& fen, int depth, const string& mode, const string& focus) {
    NODES = 0;
    TT.clear();
std::memset(KILLERS, 0, sizeof(KILLERS));
std::memset(HISTORY, 0, sizeof(HISTORY));


    Board board(fen);
    ROOT_SIDE = board.sideToMove();

    cout << "\nΣκέφτομαι... (Σειρά έχουν τα: " << ((ROOT_SIDE == Color::WHITE) ? "Λευκά" : "Μαύρα") << ")\n" << flush;

    if (!focus.empty()) {
        Move mv = uci::parseSan(board, focus);
        if (mv != Move::NO_MOVE) {
            if (mode == "quiet" && !is_quiet(board, mv)) {
                cout << "Η κίνηση δεν είναι ήσυχη, παραλείπεται.\n";
            } else {
                board.makeMove(mv);
                pair<bool, Tree> result = has_forced_mate(board, depth - 1, depth, mode, 1);
                board.unmakeMove(mv);
                if (result.first) {
                    cout << "--> Εξετάζω: " << focus << "!  [Βρέθηκε ματ!]\n";
                    Tree single_tree;
                    TreePtr node = make_shared<Node>();
                    node->move = mv;
                    node->children = result.second;
                    single_tree.push_back(node);
                    return single_tree;
                } else {
                    cout << "--> Εξετάζω: " << focus << "  [Δεν οδηγεί σε υποχρεωτικό ματ]\n";
                }
            }
        } else {
            cout << "Λάθος μορφή κίνησης.\n";
        }
    }

    Tree best_tree;
    for (int d = 1; d <= depth; ++d) {
        cout << "\n--- Αναζήτηση σε βάθος " << d << " plies ---\n";
        Movelist moves;
        movegen::legalmoves(moves, board);

        if (mode == "quiet") {
            Movelist quiet_moves;
            for (size_t i = 0; i < moves.size(); ++i) {
                if (is_quiet(board, moves[i])) quiet_moves.add(moves[i]);
            }
            moves = quiet_moves;
            if (moves.size() == 0) break;
        }

        TT.clear();
        vector<Move> root_moves = order_moves(board, moves, "", 0);
        bool found_here = false;

        for (size_t i = 0; i < root_moves.size(); ++i) {
            Move mv = root_moves[i];
            string san = uci::moveToSan(board, mv);
            board.makeMove(mv);
            pair<bool, Tree> result = has_forced_mate(board, d - 1, d, mode, 1);
            board.unmakeMove(mv);

            if (result.first) {
                cout << "--> Εξετάζω: " << san << "!  [Βρέθηκε ματ!]\n";
                best_tree.clear();
                TreePtr node = make_shared<Node>();
                node->move = mv;
                node->children = result.second;
                best_tree.push_back(node);
                found_here = true;
                break;
            } else {
                cout << "--> Εξετάζω: " << san << "\n";
            }
        }
        if (found_here) return best_tree;
    }
    return best_tree;
}

void run_solver_on_fen(const string& fen, int full_moves_mate) {
    Board board(fen);
    cout << "\nΤύπος ανάλυσης:\n1. Force mate (όλες οι κινήσεις επιτρέπονται)\n2. Ήσυχη πρώτη κίνηση μόνο\nΕπιλογή: ";
    string choice;
    cin >> choice;
    string mode = (choice == "2") ? "quiet" : "force";

    cout << "Αν θέλεις να εξεταστεί μόνο μία κίνηση (π.χ. Qd7+), γράψε την εδώ (αλλιώς Enter):\n";
    string focus;
    cin.ignore();
    getline(cin, focus);

    int depth = full_moves_mate * 2;
    auto start = chrono::high_resolution_clock::now();
    Tree mate_tree = find_first_forced_move(fen, depth, mode, focus);
    auto end = chrono::high_resolution_clock::now();

    chrono::duration<double> elapsed = end - start;
    uint64_t nps = (elapsed.count() > 0) ? static_cast<uint64_t>(NODES / elapsed.count()) : 0;

    cout << "\nΑποτελέσματα:\n";
    if (!mate_tree.empty()) {
        cout << "\n=== ΠΛΗΡΕΣ ΔΕΝΤΡΟ ΛΥΣΗΣ ===\n";
        Board temp_board(fen);
        print_tree(temp_board, mate_tree);
        cout << "==========================\n";
    } else {
        cout << "Δεν βρέθηκε υποχρεωτικό ματ.\n";
    }
    cout << "\nΧρόνος: " << fixed << elapsed.count() << " δευτερόλεπτα\n";
    cout << "Θέσεις που εξετάστηκαν: " << NODES << "\n";
    cout << "Ταχύτητα: " << nps << " θέσεις/δευτερόλεπτο\n";
}

// ============================================================================
// SELF-PLAY DATA GENERATOR ΓΙΑ ΕΚΠΑΙΔΕΥΣΗ ΔΙΚΟΥ ΜΑΣ NNUE (100% MONTE CRISTO)
// ============================================================================
void generate_selfplay_data(int num_games, int search_depth = 6) {
    std::ofstream out("/storage/emulated/0/mc_dataset.txt", std::ios::app);
    if (!out.is_open()) {
        std::cout << "Σφάλμα: Δεν μπόρεσε να ανοίξει το αρχείο mc_dataset.txt!\n";
        return;
    }

    std::mt19937 rng(std::chrono::steady_clock::now().time_since_epoch().count());
    long long total_positions = 0;
    auto batch_start = std::chrono::steady_clock::now();

    std::cout << "\n=== Εκκίνηση Self-Play για " << num_games << " παρτίδες (Depth " << search_depth << ") ===\n";

    struct SamplePos {
        std::string fen;
        int white_eval; // Σκορ πάντα από την πλευρά των Λευκών
    };

    for (int g = 1; g <= num_games; ++g) {
        chess::Board board("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
        std::vector<SamplePos> game_samples;
        int ply_count = 0;
        double game_result = 0.5; // 1.0 = White win, 0.5 = Draw, 0.0 = Black win

        // 1. Παίζουμε 8 τυχαίες κινήσεις στην αρχή για ποικιλία ανοιγμάτων
        for (int r = 0; r < 8; ++r) {
            chess::Movelist r_moves;
            chess::movegen::legalmoves(r_moves, board);
            if (r_moves.size() == 0) break;
            std::uniform_int_distribution<int> dist(0, r_moves.size() - 1);
            board.makeMove(r_moves[dist(rng)]);
            ply_count++;
        }

        // 2. Το Monte Cristo παίζει μόνο του την υπόλοιπη παρτίδα
        while (ply_count < 220) {
            chess::Movelist moves;
            chess::movegen::legalmoves(moves, board);

            if (moves.size() == 0) {
                if (board.inCheck()) {
                    game_result = (board.sideToMove() == chess::Color::WHITE) ? 0.0 : 1.0;
                } else {
                    game_result = 0.5; // Πατ
                }
                break;
            }

            if (check_draw(board) || is_insufficient_material(board)) {
                game_result = 0.5;
                break;
            }

            // Αναζήτηση με τη δική σου alphabeta
            ai_interrupt_flag = false;
            MAX_SEARCH_TIME_MS = 2000; // Μέγιστο 2 δευτ. ασφαλείας
            start_time = std::chrono::steady_clock::now();
            chess::Move best_move = moves.front();
            int score = 0;

            try {
                for (int d = 1; d <= search_depth; ++d) {
                    chess::Move curr_best = chess::Move::NO_MOVE;
                    int s = alphabeta(-INF, INF, d, board, 0, curr_best);
                    if (curr_best != chess::Move::NO_MOVE) {
                        best_move = curr_best;
                        score = s;
                    }
                    if (std::abs(score) >= MATE_VALUE - 100) break;
                }
            } catch (const SearchInterruptException&) {}

            // Αποθηκεύουμε τη θέση αν δεν είναι σαχ, δεν είναι capture και δεν είναι κοντά σε ματ
            if (!board.inCheck() && !board.isCapture(best_move) && std::abs(score) < 2500) {
                int w_score = (board.sideToMove() == chess::Color::WHITE) ? score : -score;
                game_samples.push_back({board.getFen(), w_score});
            }

            // Αν το σκορ ξεφύγει πάνω από 9.00 πιόνια (900 cp), τελειώνουμε νωρίς την παρτίδα (Adjudication)
            if (std::abs(score) >= 900 && std::abs(score) < MATE_VALUE - 100) {
                bool side_winning = (score > 0);
                if (board.sideToMove() == chess::Color::WHITE) game_result = side_winning ? 1.0 : 0.0;
                else game_result = side_winning ? 0.0 : 1.0;
                break;
            }

            board.makeMove(best_move);
            ply_count++;
        }

        // Γράφουμε όλες τις θέσεις της παρτίδας στο αρχείο μαζί με το τελικό αποτέλεσμα
        for (const auto& sp : game_samples) {
            out << sp.fen << " | " << sp.white_eval << " | " << game_result << "\n";
            total_positions++;
        }
        out.flush();

        if (g % 10 == 0 || g == num_games) {
            auto now = std::chrono::steady_clock::now();
            long long secs = std::chrono::duration_cast<std::chrono::seconds>(now - batch_start).count();
            std::cout << "Παρτίδα " << g << "/" << num_games 
                      << " | Θέσεις: " << total_positions 
                      << " | Χρόνος: " << secs << "s\n" << std::flush;
        }
    }
    std::cout << "\nΟλοκληρώθηκε! Συνολικές θέσεις στο mc_dataset.txt: " << total_positions << "\n";
}

// ============================================================================
// ΚΥΡΙΟ ΜΕΝΟΥ ΠΡΟΓΡΑΜΜΑΤΟΣ (MAIN)
// ============================================================================
// ============================================================================
// ΚΥΡΙΟ ΜΕΝΟΥ ΠΡΟΓΡΑΜΜΑΤΟΣ (MAIN)
// ============================================================================
// ============================================================================
// ΑΠΕΥΘΕΙΑΣ ΑΓΩΝΑΣ: MONTE CRISTO NNUE vs CLASSIC HCE (ELO TEST)
// ============================================================================
void run_nnue_vs_hce_match(int num_games = 10, int fixed_depth = 10) {
    int g_new = 7, g_old = 6;
    std::cout << "Ποια γενιά θα είναι ο Παίκτης Α (π.χ. 7); ";
    std::cin >> g_new;
    std::cout << "Ποια γενιά θα είναι ο Παίκτης Β (π.χ. 6, ή 0 για Classic HCE); ";
    std::cin >> g_old;

    std::string path_new = "/storage/emulated/0/gen_" + std::to_string(g_new) + " montecristo_net.bin";
    std::string path_old = "/storage/emulated/0/gen_" + std::to_string(g_old) + " montecristo_net.bin";

    auto net_new = mc_nnue;
    auto net_old = mc_nnue;

    if (!net_new.load(path_new)) {
        std::cout << "Σφάλμα: Δεν βρέθηκε το " << path_new << "!\n";
        return;
    }

    bool vs_hce = (g_old == 0);
    if (!vs_hce && !net_old.load(path_old)) {
        std::cout << "Σφάλμα: Δεν βρέθηκε το " << path_old << "!\n";
        return;
    }

    std::string name_new = "Gen " + std::to_string(g_new);
    std::string name_old = vs_hce ? "Classic HCE" : ("Gen " + std::to_string(g_old));

    int new_wins = 0, old_wins = 0, draws = 0;

    std::cout << "\n=== ΑΓΩΝΑΣ: " << name_new << " vs " << name_old 
              << " (" << num_games << " παρτίδες, Βάθος " << fixed_depth << ") ===\n";

    for (int g = 1; g <= num_games; ++g) {
        chess::Board board("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
        bool new_is_white = (g % 2 == 1);

        // Ίδιο τυχαίο άνοιγμα ανά ζευγάρι παρτίδων (1 φορά με Λευκά, 1 φορά με Μαύρα)
        std::mt19937 pair_rng(100 + (g + 1) / 2);
        for (int r = 0; r < 4; ++r) {
            chess::Movelist rm;
            chess::movegen::legalmoves(rm, board);
            if (rm.size() == 0) break;
            std::uniform_int_distribution<int> d(0, rm.size() - 1);
            board.makeMove(rm[d(pair_rng)]);
        }

        int ply = 0;
        double result = 0.5;

        while (ply < 250) {
            chess::Movelist moves;
            chess::movegen::legalmoves(moves, board);
            if (moves.size() == 0) {
                if (board.inCheck()) result = (board.sideToMove() == chess::Color::WHITE) ? 0.0 : 1.0;
                else result = 0.5;
                break;
            }
            if (check_draw(board) || is_insufficient_material(board)) {
                result = 0.5;
                break;
            }

            // Επιλογή εγκεφάλου ανάλογα με το ποιος έχει σειρά
            bool is_new_turn = (board.sideToMove() == chess::Color::WHITE) ? new_is_white : !new_is_white;
            if (is_new_turn) {
                USE_MC_NNUE = true;
                mc_nnue = net_new;
            } else {
                USE_MC_NNUE = !vs_hce;
                if (!vs_hce) mc_nnue = net_old;
            }

            ai_interrupt_flag = false;
            MAX_SEARCH_TIME_MS = 60000;
            start_time = std::chrono::steady_clock::now();
            chess::Move best_move = moves.front();
            int score = 0;

            try {
                for (int d = 1; d <= fixed_depth; ++d) {
                    chess::Move curr = chess::Move::NO_MOVE;
                    int s = alphabeta(-INF, INF, d, board, 0, curr);
                    if (!ai_interrupt_flag.load() && curr != chess::Move::NO_MOVE) {
                        best_move = curr;
                        score = s;
                    }
                    if (std::abs(score) >= MATE_VALUE - 100) break;
                }
            } catch (const SearchInterruptException&) {}

            if (std::abs(score) >= 1000 && std::abs(score) < MATE_VALUE - 100) {
                bool side_wins = (score > 0);
                result = (board.sideToMove() == chess::Color::WHITE) ? (side_wins ? 1.0 : 0.0) : (side_wins ? 0.0 : 1.0);
                break;
            }

            board.makeMove(best_move);
            ply++;
        }

        if (result == 0.5) draws++;
        else if ((result == 1.0 && new_is_white) || (result == 0.0 && !new_is_white)) new_wins++;
        else old_wins++;

        std::cout << "Παρτίδα " << g << "/" << num_games
                  << " (" << (new_is_white ? (name_new + "=Λευκά") : (name_new + "=Μαύρα")) << ")"
                  << " | " << name_new << ": " << new_wins << " - " << name_old << ": " << old_wins 
                  << " - Ισοπαλίες: " << draws << "\n" << std::flush;
    }

    USE_MC_NNUE = true;
    double new_score = new_wins + 0.5 * draws;
    double pct = (new_score / num_games) * 100.0;
    std::cout << "\n=== ΤΕΛΙΚΟ ΣΚΟΡ: " << name_new << " " << new_score << " - " 
              << (num_games - new_score) << " " << name_old << " (" << pct << "%) ===\n";
}

bool load_nnue_smart(const char* argv0) {
    if (mc_nnue.load("montecristo_net.bin")) return true;

    if (argv0 != nullptr) {
        std::string exe_path(argv0);
        size_t pos = exe_path.find_last_of("/\\");
        if (pos != std::string::npos) {
            std::string dir = exe_path.substr(0, pos + 1);
            if (mc_nnue.load(dir + "montecristo_net.bin")) return true;
        }
    }

    if (mc_nnue.load("/storage/emulated/0/montecristo_net.bin")) return true;
    if (mc_nnue.load("/storage/emulated/0/DroidFish/uci/montecristo_net.bin")) return true;

    return false;
}

void uci_go(chess::Board board, int move_time_ms, int max_depth, bool start_pondering, bool is_infinite) {
    NODES = 0;
    start_time = std::chrono::steady_clock::now();
    long long init_ms = std::chrono::duration_cast<std::chrono::milliseconds>(start_time.time_since_epoch()).count();
    search_start_ms.store(init_ms, std::memory_order_relaxed);
    MAX_SEARCH_TIME_MS = move_time_ms;
    is_pondering.store(start_pondering, std::memory_order_relaxed);
    ai_interrupt_flag.store(false);

    chess::Movelist moves;
    chess::movegen::legalmoves(moves, board);

    if (moves.empty()) {
        std::cout << "bestmove 0000" << std::endl;
        return;
    }

    chess::Move best_move_full = moves.front();
    chess::Move ponder_move_full = chess::Move::NO_MOVE;
    int best_score_full = 0;
    int first_guess = 0;

    std::atomic<chess::Move> shared_best_move(best_move_full);
    std::atomic<int> shared_best_score(0);
    std::vector<std::thread> helpers;

    for (int id = 1; id <= 2; ++id) {
        helpers.push_back(std::thread(
            lazy_smp_worker,
            id,
            false,
            board,
            first_guess,
            init_ms,
            ((start_pondering || is_infinite) ? 3600000 : MAX_SEARCH_TIME_MS),
            std::ref(shared_best_move),
            std::ref(shared_best_score)
        ));
    }

    for (int depth = 1; depth <= max_depth; ++depth) {
        if (!is_pondering.load(std::memory_order_relaxed) && !is_infinite) {
            long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            long long elapsed_ms = now_ms - search_start_ms.load(std::memory_order_relaxed);
            if (depth > 1 && elapsed_ms >= (MAX_SEARCH_TIME_MS - 15)) {
                ai_interrupt_flag.store(true);
                break;
            }
        }

        chess::Move current_best = chess::Move::NO_MOVE;
        try {
            int alpha = -INF;
            int beta = INF;
            int delta = 35;

            if (depth >= 4 && std::abs(first_guess) < MATE_VALUE - 200) {
                alpha = std::max(-INF, first_guess - delta);
                beta = std::min(INF, first_guess + delta);
            }

            int score = 0;
            while (true) {
                score = alphabeta(alpha, beta, depth, board, 0, current_best);
                if (ai_interrupt_flag.load()) break;

                if (score <= alpha) {
                    beta = (alpha + beta) / 2;
                    alpha = std::max(-INF, alpha - delta);
                    delta += delta / 2;
                } else if (score >= beta) {
                    beta = std::min(INF, beta + delta);
                    delta += delta / 2;
                    if (current_best != chess::Move::NO_MOVE) {
                        best_move_full = current_best;
                        shared_best_move.store(best_move_full, std::memory_order_relaxed);
                    }
                } else {
                    break;
                }
            }

            if (!ai_interrupt_flag.load()) {
                if (current_best != chess::Move::NO_MOVE) {
                    best_move_full = current_best;
                    shared_best_move.store(best_move_full, std::memory_order_relaxed);
                }

                ponder_move_full = chess::Move::NO_MOVE;
                if (PV_LENGTH[0] >= 2 && PV_TABLE[0][1] != chess::Move::NO_MOVE) {
                    ponder_move_full = PV_TABLE[0][1];
                } else if (best_move_full != chess::Move::NO_MOVE) {
                    board.makeMove(best_move_full);
                    uint64_t next_hash = board.hash();
                    int next_idx = next_hash % TT_SIZE;
                    if (main_tt_table[next_idx].valid && 
                        main_tt_table[next_idx].hash == next_hash && 
                        main_tt_table[next_idx].best_move != chess::Move::NO_MOVE) {
                        
                        chess::Movelist opp_moves;
                        chess::movegen::legalmoves(opp_moves, board);
                        for (size_t m = 0; m < opp_moves.size(); ++m) {
                            if (opp_moves[m] == main_tt_table[next_idx].best_move) {
                                ponder_move_full = opp_moves[m];
                                break;
                            }
                        }
                    }
                    board.unmakeMove(best_move_full);
                }

                best_score_full = score;
                shared_best_score.store(score, std::memory_order_relaxed);
                first_guess = score;

                auto now = std::chrono::steady_clock::now();
                long long ms = std::max(1LL, (long long)std::chrono::duration_cast<std::chrono::milliseconds>(now - start_time).count());
                uint64_t nps = (NODES * 1000ULL) / ms;

                std::string pv_str = "";
                if (PV_LENGTH[0] > 0) {
                    for (int i = 0; i < PV_LENGTH[0]; ++i) {
                        if (PV_TABLE[0][i] == chess::Move::NO_MOVE) break;
                        if (!pv_str.empty()) pv_str += " ";
                        pv_str += chess::uci::moveToUci(PV_TABLE[0][i]);
                    }
                }
                if (pv_str.empty()) {
                    pv_str = chess::uci::moveToUci(best_move_full);
                }
                if (PV_LENGTH[0] < 2 && ponder_move_full != chess::Move::NO_MOVE) {
                    pv_str += " " + chess::uci::moveToUci(ponder_move_full);
                }

                std::cout << "info depth " << depth << " score ";
                if (best_score_full > MATE_VALUE - 100) {
                    int plys = MATE_VALUE - best_score_full;
                    std::cout << "mate " << ((plys + 1) / 2);
                } else if (best_score_full < -MATE_VALUE + 100) {
                    int plys = MATE_VALUE + best_score_full;
                    std::cout << "mate -" << ((plys + 1) / 2);
                } else {
                    std::cout << "cp " << best_score_full;
                }
                std::cout << " nodes " << NODES
                          << " nps " << nps
                          << " time " << ms
                          << " pv " << pv_str << std::endl;
            }

            if (std::abs(best_score_full) >= MATE_VALUE - 100) {
                if (!is_pondering.load(std::memory_order_relaxed) && !is_infinite) {
                    ai_interrupt_flag.store(true);
                    break;
                }
            }
        } catch (const SearchInterruptException&) {
            ai_interrupt_flag.store(true);
            break;
        }
    }

    while (is_pondering.load(std::memory_order_relaxed) && !ai_interrupt_flag.load(std::memory_order_relaxed)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    ai_interrupt_flag.store(true);
    for (auto& helper : helpers) {
        if (helper.joinable()) helper.join();
    }

    if (shared_best_move.load() != chess::Move::NO_MOVE) {
        best_move_full = shared_best_move.load();
    }

    if (ponder_move_full != chess::Move::NO_MOVE) {
        std::cout << "bestmove " << chess::uci::moveToUci(best_move_full)
                  << " ponder " << chess::uci::moveToUci(ponder_move_full) << std::endl;
    } else {
        std::cout << "bestmove " << chess::uci::moveToUci(best_move_full) << std::endl;
    }
}


void run_uci_protocol(chess::Board& board) {
    std::thread search_thread;
    std::string line;

    std::cout << "id name Monte Cristo NNUE 3" << std::endl;
    std::cout << "id author John Goutoglou" << std::endl;
    std::cout << "option name Hash type spin default 128 min 16 max 1024" << std::endl;
    std::cout << "option name Threads type spin default 3 min 1 max 8" << std::endl;
    std::cout << "option name Ponder type check default true" << std::endl;
    std::cout << "uciok" << std::endl;

    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) continue;

        std::istringstream iss(line);
        std::string token;
        iss >> token;

        if (token == "uci") {
            std::cout << "id name Monte Cristo NNUE 3" << std::endl;
            std::cout << "id author John Goutoglou" << std::endl;
            std::cout << "option name Hash type spin default 128 min 16 max 1024" << std::endl;
            std::cout << "option name Threads type spin default 3 min 1 max 8" << std::endl;
            std::cout << "option name Ponder type check default true" << std::endl;
            std::cout << "uciok" << std::endl;
        }
        else if (token == "isready") {
            std::cout << "readyok" << std::endl;
        }
        else if (token == "ucinewgame") {
            is_pondering.store(false);
            ai_interrupt_flag.store(true);
            if (search_thread.joinable()) {
                search_thread.join();
            }
            for (int i = 0; i < TT_SIZE; i++) {
                main_tt_table[i].valid = false;
                main_tt_table[i].hash = 0;
            }
            board.setFen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
        }
        else if (token == "position") {
            is_pondering.store(false);
            ai_interrupt_flag.store(true);
            if (search_thread.joinable()) {
                search_thread.join();
            }

            std::string sub;
            iss >> sub;
            if (sub == "startpos") {
                board.setFen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
                iss >> sub;
            } else if (sub == "fen") {
                std::string fen_str, part;
                while (iss >> part && part != "moves") {
                    if (!fen_str.empty()) fen_str += " ";
                    fen_str += part;
                }
                board.setFen(fen_str);
            }

            std::string move_str;
            while (iss >> move_str) {
                chess::Move mv = chess::uci::uciToMove(board, move_str);
                if (mv != chess::Move::NO_MOVE) {
                    board.makeMove(mv);
                }
            }
        }
        else if (token == "go") {
            is_pondering.store(false);
            ai_interrupt_flag.store(true);
            if (search_thread.joinable()) {
                search_thread.join();
            }

            int wtime = -1, btime = -1, winc = 0, binc = 0, movetime = -1, depth = 64, movestogo = 30;
            bool infinite = false;
            bool ponder_flag = false;
            std::string param;

            while (iss >> param) {
                if (param == "wtime") iss >> wtime;
                else if (param == "btime") iss >> btime;
                else if (param == "winc") iss >> winc;
                else if (param == "binc") iss >> binc;
                else if (param == "movetime") iss >> movetime;
                else if (param == "depth") iss >> depth;
                else if (param == "movestogo") iss >> movestogo;
                else if (param == "infinite") infinite = true;
                else if (param == "ponder") ponder_flag = true;
            }

            int allocated_ms = 2000;
            if (infinite) {
                allocated_ms = 3600000;
            } else if (movetime > 0) {
                allocated_ms = std::max(50, movetime - 30);
            } else {
                int my_time = (board.sideToMove() == chess::Color::WHITE) ? wtime : btime;
                int my_inc  = (board.sideToMove() == chess::Color::WHITE) ? winc : binc;
                if (my_time > 0) {
                    allocated_ms = (my_time / movestogo) + (my_inc * 3) / 4;
                    allocated_ms = std::min(allocated_ms, my_time / 2);
                    allocated_ms = std::max(50, allocated_ms - 30);
                }
            }

            search_thread = std::thread(uci_go, board, allocated_ms, depth, ponder_flag, infinite);
        }
        else if (token == "ponderhit") {
            long long now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            search_start_ms.store(now_ms, std::memory_order_relaxed);
            is_pondering.store(false, std::memory_order_relaxed);
        }
        else if (token == "stop") {
            is_pondering.store(false);
            ai_interrupt_flag.store(true);
            if (search_thread.joinable()) {
                search_thread.join();
            }
        }
        else if (token == "quit") {
            is_pondering.store(false);
            ai_interrupt_flag.store(true);
            if (search_thread.joinable()) {
                search_thread.join();
            }
            break;
        }
    }
}


int main(int argc, char* argv[]) {
    std::cout.setf(std::ios::unitbuf);
    setvbuf(stdout, NULL, _IONBF, 0);

    init_lmr_table();
    USE_MC_NNUE = load_nnue_smart(argc > 0 ? argv[0] : nullptr);

    std::string first_cmd;
    if (std::cin >> first_cmd) {
        if (!first_cmd.empty() && first_cmd.back() == '\r') first_cmd.pop_back();

        if (first_cmd == "uci") {
            chess::Board board("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
            run_uci_protocol(board);
            return 0;
        }
    }

    if (USE_MC_NNUE) {
        cout << "\033[1;32m[OK] Το 100% δικό σου Monte Cristo NNUE φορτώθηκε επιτυχώς!\033[0m\n";
    } else {
        cout << "\033[1;31m[!] Δεν βρέθηκε το montecristo_net.bin (Χρήση κλασικού Eval).\033[0m\n";
    }

    string choice = first_cmd;
    bool first_loop = true;

    while (true) {
        if (!first_loop) {
            cout << "\n=== Monte Cristo Mate Solver & AI Game (C++) ===\n";
            cout << "Ενεργός Εγκέφαλος: " << (USE_MC_NNUE ? "\033[1;36mMonte Cristo NNUE (AI)\033[0m" : "\033[1;33mClassic HCE (Χειροποίητο)\033[0m") << "\n";
            cout << "1. Αποθήκευση νέου FEN με περιγραφή\n";
            cout << "2. Προβολή/Λύση αποθηκευμένου ή νέου FEN (Εύρεση Ματ)\n";
            cout << "3. Διαδραστικό Παιχνίδι (Interactive Gameplay vs AI) 🎮\n";
            cout << "4. Παραγωγή Δεδομένων Εκπαίδευσης (Self-Play NNUE) 🧠\n";
            cout << "5. Εναλλαγή Εγκεφάλου (NNUE <-> Classic Eval) 🔄\n";
            cout << "6. Αγώνας NNUE vs Classic HCE (10 παρτίδες, Βάθος 10) ⚔️\n";
            cout << "7. Έξοδος\n";
            cout << "Επιλογή: ";
            cin >> choice;
        }
        first_loop = false;

        if (choice == "1") {
            string fen, desc;
            cout << "Δώσε νέο FEN:\n";
            cin.ignore();
            getline(cin, fen);
            cout << "Δώσε περιγραφή (π.χ. 'Ματ σε 2'): ";
            getline(cin, desc);
            save_fen(fen, desc);
        } else if (choice == "2") {
            pair<string, string> fen_desc = select_fen_or_new();
            if (!fen_desc.first.empty()) {
                cout << "(" << fen_desc.second << ") Ματ σε πόσες πλήρεις κινήσεις; ";
                int moves_count;
                cin >> moves_count;
                run_solver_on_fen(fen_desc.first, moves_count);
            }
        } else if (choice == "3") {
            interactive_gameplay();
        } else if (choice == "4") {
            cout << "Πόσες παρτίδες να παίξει (π.χ. 20 για δοκιμή, 5000 για εκπαίδευση); ";
            int g_count;
            cin >> g_count;
            generate_selfplay_data(g_count, 6);
        } else if (choice == "5") {
            USE_MC_NNUE = !USE_MC_NNUE;
            cout << ">> Αλλαγή εγκεφάλου σε: " << (USE_MC_NNUE ? "Monte Cristo NNUE" : "Classic HCE") << "\n";
        } else if (choice == "6") {
            int g_num, depth_num;
            cout << "Πόσες παρτίδες να παίξουν (π.χ. 40 ή 100); ";
            cin >> g_num;
            cout << "Σε ποιο βάθος (π.χ. 8 ή 10); ";
            cin >> depth_num;
            run_nnue_vs_hce_match(g_num, depth_num);
        } else if (choice == "7") {
            cout << "Έγινε έξοδος.\n";
            break;
        } else {
            cout << "\n=== Monte Cristo Mate Solver & AI Game (C++) ===\n";
            cout << "Πληκτρολόγησε 1-7 για το μενού (ή 'uci' για πρωτόκολλο UCI).\n";
        }
    }
    return 0;
}
