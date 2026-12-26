# ♟ Dialogos & Monte Cristo (Android Chess Engines)

Δύο σκακιστικές μηχανές (**Dialogos** σε Python και **Monte Cristo** σε C++), σχεδιασμένες και δοκιμασμένες ώστε να τρέχουν απευθείας σε κινητά τηλέφωνα και ταμπλέτες Android.

*(English version follows below)*

---

## 🧠 Αρχιτεκτονική NNUE & Εκπαίδευση (Self-Play)

Η κύρια έκδοση της μηχανής **Monte Cristo** (`Monte cristo NNUE 3.cxx`) χρησιμοποιεί το δικό της, πρωτότυπο νευρωνικό δίκτυο **NNUE** (`montecristo_net.bin`), το οποίο δεν προέρχεται από καμία άλλη μηχανή:
* **Πρωτότυπη Βάση:** Το δίκτυο ξεκίνησε μαθαίνοντας από την αρχική, χειροποίητη αξιολόγηση (evaluation) της μηχανής.
* **Εξέλιξη μέσω Self-Play:** Μέσα από διαδοχικές γενιές αυτο-εκπαίδευσης (self-play generations) με το εργαλείο `mc_trainer v2.cxx`, η μηχανή βελτίωσε αυτόνομα τη στρατηγική και τακτική της κρίση.
* **Σύγχρονο Search:** Συνδυάζει PVS, Iterative Deepening, Transposition Table, Quiescence Search, Null Move Pruning και Late Move Reductions (LMR).

---

## 📱 Οδηγός Εκτέλεσης σε Android (Βήμα-Βήμα)

### Επιλογή 1: Έκδοση C++ με NNUE (Monte Cristo) — *Ισχυρότερη (~2600 Elo)*
1. Κατεβάστε την εφαρμογή **Cxxdroid** από το Google Play Store.
2. Κατεβάστε στον **ίδιο φάκελο** στη συσκευή σας τα εξής 3 αρχεία από το αποθετήριο:
   * `Monte cristo NNUE 3.cxx` (ο κώδικας της μηχανής)
   * `chess.hpp` (η βιβλιοθήκη κανόνων)
   * `montecristo_net.bin` (το αρχείο του νευρωνικού δικτύου NNUE)
3. Ανοίξτε το `Monte cristo NNUE 3.cxx` μέσα στο **Cxxdroid**.
4. *(Προαιρετικό, για μέγιστη ταχύτητα και ισχύ)*: Πηγαίνετε στα **Settings -> Compilation arguments** και προσθέστε: `-Wall -std=c++23 -O3`.
5. Πατήστε **Run (▶)** για να παίξετε.

### Επιλογή 2: Έκδοση Python (Dialogos)
1. Κατεβάστε την εφαρμογή **Pydroid 3** από το Google Play Store.
2. Κατεβάστε το αρχείο `dialogos original.py` στη συσκευή σας.
3. Ανοίξτε το **Pydroid 3**, πηγαίνετε στο μενού **Pip** και εγκαταστήστε τη βιβλιοθήκη `python-chess`.
4. Ανοίξτε το `dialogos original.py` και πατήστε **Play (▶)**.

### Επιλογή 3: Εργαλεία Επίλυσης Ματ (Mat Solvers σε C++ & Python)
Για τον εντοπισμό εξαναγκασμένων ματ σε σκακιστικά προβλήματα και θέσεις:
* **Έκδοση C++ (`mat solver.cxx`):** Κατεβάστε στον ίδιο φάκελο τα `mat solver.cxx` και `chess.hpp`, ανοίξτε το `mat solver.cxx` στο **Cxxdroid** (με `-O3` στα Compilation arguments) και πατήστε **Run (▶)**.
* **Έκδοση Python (`solver mat.py`):** Κατεβάστε το `solver mat.py`, ανοίξτε το στο **Pydroid 3** (αφού έχετε εγκαταστήσει το `python-chess` από το Pip) και πατήστε **Play (▶)**.

* *(Σημείωση για την Επιλογή 6 — Αγώνας Γενεών NNUE vs Classic HCE)*: Η επιλογή **6** στο μενού επιτρέπει τη σύγκριση διαφορετικών γενεών δικτύου μεταξύ τους (ή με `0` για την παλιά Classic HCE) και αναζητά τα αρχεία στον φάκελο `/storage/emulated/0/` με μορφή ονόματος `gen_X montecristo_net.bin` (π.χ. `gen_9 montecristo_net.bin`).
* 
---

## 💡 Η Ιστορία Πίσω από τις Μηχανές (Conversational Coding)

Αυτό το project αποτελεί ένα **πείραμα Conversational Coding** διάρκειας δύο ετών. Ως λάτρης του σκακιού χωρίς σπουδές ή γνώσεις προγραμματισμού, κατάφερα —μέσα από συνεχή καθοδήγηση, δοκιμές και συνεργασία με εργαλεία Τεχνητής Νοημοσύνης (Google Gemini & GPT)— να ενώσω τα κομμάτια του παζλ και να δημιουργήσω τις σκακιστικές μηχανές που ονειρευόμουν.

---

## 🌍 English Summary (README)

### 🧠 Original NNUE & Self-Play Generations
**Monte Cristo** (`Monte cristo NNUE 3.cxx`) features an original **NNUE** neural network (`montecristo_net.bin`), trained from scratch via self-play generations (`mc_trainer v2.cxx`) starting from the engine's original hand-crafted evaluation.

### 📱 Quick Start on Android
* **C++ NNUE Engine (Recommended):** Install **Cxxdroid**, place `Monte cristo NNUE 3.cxx`, `chess.hpp`, and `montecristo_net.bin` in the **same folder**, enable `-O3` optimization in compiler settings, and tap **Run (▶)**.
* **Python Engine:** Install **Pydroid 3**, install `python-chess` via Pip, open `dialogos original.py`, and tap **Play (▶)**.

* *(Note for Menu Option 6 — Generation Benchmark Match)*: Option **6** lets you pit different NNUE generations against each other (or enter `0` for Classic HCE) by loading files formatted as `/storage/emulated/0/gen_X montecristo_net.bin` (e.g., `gen_9 montecristo_net.bin`).
* 

* **Mat Solvers (C++ & Python):** Run `mat solver.cxx` (with `chess.hpp` in the same folder) via **Cxxdroid**, or `solver mat.py` (with `python-chess`) via **Pydroid 3** to solve forced checkmate positions.
* 

### 💡 About This Project
A two-year **Conversational Coding** experiment. With zero prior programming background, I directed AI assistants (Google Gemini & GPT) to design, tune, and train these engines from the ground up.

---

## 📜 Credits & Licensing
* **Concept, Architecture & Training Loop:** John Goutoglou (through AI collaboration with Gemini & GPT).
* **Move Generation (C++):** Uses the open-source [chess-library](https://github.com "Disservin chess-library on GitHub") by Disservin (`chess.hpp`) under the MIT License.
