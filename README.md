# Dialogos Chess AI

# Dialogos Chess Engine

Dialogos is a strategic, complete chess engine written in Python. It features a highly tuned evaluation function, sophisticated move ordering, and tactical quiescence search, achieving a performance equivalent to 2000+ Elo against top chess platform bots (e.g., Chess.com's Wally).

## 💡 The Story Behind the Engine (My Journey with AI)
This project is a unique experiment in Conversational Coding. 

As a passionate chess enthusiast with zero background in computer science or programming, I wanted to see if I could bring my chess vision to life. Over the course of 1.5 years, I built this engine piece by piece through an intensive dialogue with Advanced Artificial Intelligence models. I provided the chess concepts, tactical guidelines, and rigorous benchmarking, while the AI translated my ideas into clean, functional Python code.

Dialogos stands as a proof of concept that deep domain knowledge combined with AI collaboration can produce elite software without traditional coding expertise.

## 🛠️ Engine Architecture & Features
Despite the inherent speed limitations of pure Python and running entirely without Transposition Tables (TT) to maximize execution stability, I designed Dialogos to compensate using advanced heuristics:

* **Iterative Deepening Search:** Multi-threaded loop allowing manual interrupts and ensuring a safe fallback move under strict time limits.
* **Highly Calibrated Evaluation:**
  * **Dynamic King Tables:** Defensive positioning (castling priority) in the middlegame, transforming into aggressive king centralization in the endgame.
  * **Rook Strategy:** Advanced bonuses for 7th-rank infiltration, open/semi-open file control, and positioning rooks behind passed pawns.
  * **Tactical Elements:** Strict space control, minor piece development rules, and bishop pair bonuses.
* **State-of-the-Art Move Ordering:** Fully optimized Alpha-Beta pruning using MVV-LVA, a 2-slot Killer Moves table per ply, and a History Heuristic weighted by depth.
* **Static Exchange Evaluation (SEE):** A lightning-fast, look-ahead capture filter that prunes suicidal tactics before entering deep sub-trees.
* **Ultra-Fast Quiescence Search:** Eliminates the horizon effect by stabilizing volatile capturing sequences.
* **Endgame Detector:** Automatic behavior shift when heavy pieces clear out or passed pawns become prominent.
* **Fidelity Relief CLI:** A beautifully rendered, ANSI-colored terminal chessboard interface.

## 🚀 Getting Started

### Prerequisites
* Python 3.8+
* `python-chess` library

```bash
pip install python-chess
```

### Running the Engine
Simply download `dialogos.py` from this repository and run it via your terminal:

```bash
python dialogos.py
```
Follow the on-screen prompts to select your side, set the AI thinking time limit, or paste a custom FEN position.

## 📊 Benchmarks & Performance
In my full-game testing against Chess.com's Li (a 2000 Elo bot), Dialogos secured decisive victories operating at a steady Depth 5, maintaining an average Accuracy of 86.5% with 0 blunders and 0 mistakes.

## 📱 Android Optimization & Mobile Performance
I uniquely designed and fully optimized Dialogos to run directly on mobile devices, delivering high-level tactical performance even within the hardware and resource constraints of smartphone processors.

* **Mobile Deployment:** The engine runs flawlessly on Android environments using apps like Pydroid 3 or terminal emulators like Termux.
* **Android Benchmarks:** In pure Python mobile environments, my engine achieves a steady speed of 1,500+ NPS (Nodes Per Second).
* **Tree Optimization:** Thanks to aggressive Alpha-Beta pruning, Killer Moves, and Static Exchange Evaluation (SEE), the engine severely restricts tree explosion. This allows it to reach deep tactical solutions (such as finding Depth 7 mating combinations like Qxh7+) on a mobile CPU without overheating the device or draining the battery.
* **Fidelity Relief CLI:** The interface uses an ultra-lightweight, ANSI-colored terminal chessboard that renders perfectly on mobile screens, avoiding the heavy memory overhead of standard graphical interfaces (GUIs).
* 



---

## 🚀 C++ Version: Edmond Dantes

This version is engineered to achieve high computational speeds (Knps) at the hardware level, incorporating core search structures alongside a **specialized Mat Solver function**.

### 🛠️ Architecture & Features:

- **Iterative Deepening Search:** A strategic search loop that progressively increases search depth to maintain precise control over thinking time.
- **Evaluation Function with Original Chess Knowledge:** The positional evaluation is built entirely on authentic chess understanding.
- **Move Ordering:** Advanced move sorting to prioritize and search the most promising tactical lines first within the Alpha-Beta algorithm.
- **Alpha-Beta Search & Transposition Table (TT):** A classic Alpha-Beta search backed by a transposition table (2²⁰ entries) to cache and reuse previously analyzed positions.
- **MDT Algorithm (Mate Distance TT Correction):** A custom mechanism that dynamically adjusts mate scores based on the current depth (`ply`), ensuring the engine always selects the shortest path to checkmate.
- **Tactical Quiescence Search:** A specialized search executed at the end of the main loop to stabilize tactical lines by exhaustively analyzing violent piece captures.
- **Specialized Mat Solver Mode:** A dedicated search mode tuned exclusively for solving complex chess puzzles and forcing checkmates within the required number of moves.


### 📱 Running on Android

- **Tested Environment:** The C++ version has been tested and runs smoothly on Android smartphones and tablets using the **Cxxdroid** app (available on the Google Play Store).
- **How to Run:** Place the C++ source file and the `chess.hpp` header in the same directory on your device, open the source file in **Cxxdroid**, and tap **Run**.
- **Maximum Performance (Compilation Flags):** For the fastest search speed (Knps), open Cxxdroid's **Settings -> Compilation arguments** and set the flags to:
  ```text
  -Wall -std=c++23 -fexperimental-library -O3
  ```
  

## 📜 Credits & Licensing

- **Edmond Dantes Engine & Mat Solver:** The entire strategic conception, chess knowledge base, search core algorithms, Transposition Table management, MDT logic, and pruning structures are my own intellectual work, developed over 1.5 years of intensive AI collaboration.
- **Chess Rules Engine (C++):** The C++ version utilizes the excellent open-source **`chess-library`** by developer **Disservin** (available at https://github.com). This library is included directly in the repository (`chess.hpp`) under the official MIT License, respecting the original creator's rights and solely for the purpose of ensuring a seamless compilation process for users.
- 
