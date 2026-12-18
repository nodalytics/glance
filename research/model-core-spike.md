# glance model-core spike — findings (2026-12-18)

**Status: throwaway feasibility spike, not production.** Question asked: *can a
small, local, in-process model read glance's UIs without per-app templates?* (See
[docs/models.md](../docs/models.md), "glance's core as a small, local model".)

## What we ran

- **Environment:** 8-core CPU, **no GPU**, Python 3.13, ~500 MB venv. Model ran
  at **~1 s per 1280×800 frame** on CPU.
- **Model / runtime:** PP-OCR (via `rapidocr-onnxruntime`) on **ONNX Runtime
  (CPU)**. Chosen because ONNX Runtime has a first-class **C++ API** — i.e. the
  same "in-process weights" path a C++ glance build would take — and it is the
  lightest way to test (no GPU, no PyTorch, small download).
- **Inputs:** real ACR frames we already had — a live 6-max cash table, a
  tournament action bar, and a maximized flop. (Frames contain other players'
  names/stacks and are local-only; results below are deidentified.)

## Results — read with NO per-app mapping

A small ONNX model, pointed at the raw frame with no template file, correctly read:

- **Table title / stakes line** (e.g. "… No Limit - $1 / $2 Hold'em").
- **Pot and total**, accurately (e.g. "Pot $15.47", "Total:$19.54").
- **Every seat stack** (dollar amounts), accurately.
- **Player-name labels** (seat occupancy).
- **The control buttons and amounts** — "Fold", "Call", "Raise To", "All-In",
  "Min", current blinds, bet sizes — *with their bounding boxes* (so the
  controls are both read and located).
- Dealer/chat log and client chrome (clock, status bar).

Speed: **~0.9–1.2 s/frame on CPU**, no GPU.

## The one clear limitation (honest)

**OCR does not read the card faces.** Board/hole card rank+suit glyphs are
graphical, not text; the OCR returned the centre "ACR" watermark, not the cards
(K♦ A♣ 4♠ …). Cards need a *vision* recognizer — today's deterministic glyph
engine already does this at ~conf 1.0 — or, later, a small VLM. OCR covers the
text layer; it does not replace the card reader.

## Card-read VLM spike (lab — SmolVLM-500M GGUF via llama.cpp)

Follow-on to the gap above: can a small *vision* model read the cards OCR can't?
Ran **SmolVLM-500M-Instruct** (Q8_0 model 417 MB + f16 vision projector 191 MB =
~608 MB) through **llama.cpp** (a C++ runtime, on the in-process path), on CPU,
over a tight crop of the flop band, **zero-shot** (no fine-tuning). Weights were
fetched straight from `ggml-org/SmolVLM-500M-Instruct-GGUF` and run with **no
conversion**. Prompt: *"List every playing card … rank and suit."*

- **Frame 8♣ 9♥ 3♥** → model said *"8 black spade, 9 red heart, 3 white heart."*
  Ranks **3/3 correct**; 9♥ exact; 3♥ correct suit (wrong colour word); the 8 got
  the right *colour* (black) but said spade for club. Close, not exact.
- **Frame T♣ 8♦ 8♠** → model said *"10, 8, 8, 5, 1, 2, 1, 1, 1, …"* Ranks
  **10/8/8 correct** at the start, then it **degenerated into a repetition loop**
  and produced no suits.

**Reading (honest):**

- **The model path *can* see cards.** A generic 600 MB VLM, zero-shot, read card
  *ranks* correctly on both frames and some suits exactly — something OCR cannot
  do at all. A model core can, in principle, cover the card layer too.
- **Out of the box it is not reliable enough for glance's zero-wrong-reads bar:**
  it confused same-colour suits (♠/♣), mislabelled a colour, and on one frame ran
  into a decode loop with no suits.
- **What would close the gap:** (a) fine-tune on card crops (the "retrain to add a
  capability" path); (b) constrained decoding — a grammar forcing exactly the
  expected number of cards in `rank+suit` form, plus stop tokens / a repetition
  penalty (which would have killed the loop); and (c) verify-after-act. Until a
  fine-tuned model earns trust, the **deterministic glyph engine stays as the card
  reader and the oracle** — exactly the tiered plan.
- **Compatibility confirmed:** open GGUF weights fetched and run **unmodified** in
  a C++ runtime. The only snag was llama.cpp's `-hf` auto-downloader needing SSL
  (worked around with a plain `curl`), not a model-format problem.

## Card-classifier spike (lab — tiny MobileNetV3, local torch)

Card reading reframed as **52-class (rank+suit) image classification** — smaller,
faster and far easier to make zero-wrong than a VLM, though narrow (a learned
template). Trained **MobileNetV3-small** (timm, pretrained) on the repo's
labelled card crops: `heldout_v1` (168) as train, `independent_v1` (116, a
*different* augmentation family) as val; local torch on **CPU**, 25 epochs, 23 s.
(The set also carries 12 `empty_*` slot classes → 64 total.)

- **Val (cross-augmentation): 83.6%.** It learns the task fast (0 → 84 % in 23 s,
  untuned) but 83.6 % is far below zero-wrong-reads; misses include rank
  confusions (3↔5, 2↔3, 8↔5) and near-identical empty-slot classes.
- **Real-ACR transfer: 0/6**, low confidence (0.2–0.8), on the six actual board
  cards from our two live flop frames. Suit *colour* was often right (clubs↔spades
  both black; one diamond exact; one spade exact) but ranks wrong.

**Reading (honest):**

- **The classifier approach is sound and tiny** — it learns cards quickly and
  would be ~instant and ONNX-in-process. (ONNX export itself just needs the
  `onnxscript` package; trivial.)
- But it was trained on the repo's **synthetic/augmented** crops (`blurred_*`,
  `combined_distortion_*`), a **different visual domain** from real ACR felt — so
  it does **not transfer** (0/6). Zero-wrong-reads needs **in-domain (real ACR)
  training crops**, cropped with the mapping's exact `board*` coords (this spike
  used rough even-thirds, a second confound).
- **The on-theme fix:** use the **deterministic glyph engine as the oracle to
  auto-label** a large set of real ACR card crops (it reads them at ~conf 1.0),
  then retrain. The old engine generates the training data for its successor —
  "engine as oracle" in practice, and the same move as flows-as-oracle.

## Verdict (Stage 0)

**Yes for the text layer.** A small, local, in-process model reads pot, stacks,
names, blinds and the control buttons generically and accurately, at ~1 s/frame
on CPU, with no per-app templates, on the exact runtime (ONNX Runtime) a C++
build would use.

**What "retire, don't replace" means (clarified with the user, 2026-12-18):** the
model becomes the **production** core; the current template/OCR engine is **moved
into `research/`** — retired there as the baseline/reference and verification
oracle — **not deleted**. "Don't replace" = don't throw the code away; "retire" =
move it to `research/` while the model takes over prod (the way the Python
prototype was retired to `research/`).

During the migration the design is **tiered**:

- **Text / number / control layer** → an OCR/VLM model (ONNX), generic, no
  templates. (Validated above.)
- **Card / symbol layer** → the current deterministic glyph engine *for now*
  (OCR can't read card faces), with a card-capable small VLM as the goal so this
  layer also moves onto the model and the glyph engine then retires to `research/`.
- **The deterministic engine is the verification oracle / baseline** during the
  transition — verify-after-act and money-field guards run against it until the
  model has earned trust.

## Design note: flows become *directions* + a correctness oracle

The existing FlowRunner flows (the authored ACR flows) are **not discarded** in
the model world — they are repurposed from rigid, coordinate-anchored click
scripts into two roles:

1. **Directions** — high-level guidance that tells the model *what to do* (the
   intended steps and goal of a flow), instead of hard-coded clicks. The model
   decides *how* to carry each step out on the actual screen.
2. **A correctness oracle** — the expected state at each step, which the model's
   result is **compared against to confirm it did the right thing**. This is the
   verify-after-act check, now driven by the flow's stated expectations.

So the model supplies the flexible perception + action; the flow supplies the
rails (what to attempt) and the ground truth (what success looks like). The
zero-wrong-reads / verify-after-act guarantee survives even when the executor is
a model, because the deterministic expectations stay in the flow while the
generalization moves into the model. Another case of "retire, don't replace":
flows change role, they don't disappear.

## Compatibility (fetch open weights → run in-process in C++)

Two viable runtimes, both with C++ APIs:

- **ONNX Runtime** — OCR models today; community ONNX exports exist for
  Florence-2. Used in this spike.
- **llama.cpp / GGUF** — small VLMs shipping as GGUF + an `mmproj` projector:
  **SmolVLM / SmolVLM2** (256M/500M/2.2B), **LFM3-VL-2B**, **Qwen-VL** — for the
  semantic "what card / what control is this" reading.

Caveat: compatibility is **not** automatic. Pick models that already have a GGUF
or clean ONNX path (new/unusual architectures often aren't supported until
someone adds them); prefer Apache/MIT licenses.

## Next spikes (the ladder)

0. **(done)** Can a small in-process model read our UIs? → yes, for text/controls.
1. **(done)** Card / semantic read with a small VLM (SmolVLM-500M GGUF via
   llama.cpp) → ranks yes zero-shot, suits unreliable. Grammar/constrained
   decoding **(done)** fixed the format + killed the decode loop but did **not**
   fix recognition (perception, not decoding, is the bottleneck) → needs a
   fine-tune.
2. **(done)** Card classifier (MobileNetV3, local) → learns fast (83.6 % cross-aug
   in 23 s) but 0/6 on real ACR: trained on synthetic crops, wrong visual domain.
   **Next (both tracks need this):** build a **real-ACR card dataset by
   auto-labelling crops with the deterministic glyph engine (oracle)**, then
   retrain the classifier and run the SmolVLM LoRA fine-tune on the same data.
2. **Stage 1 — generic read:** wire an *optional* model backend behind glance's
   existing state-JSON / action contracts (configure-flag, like tesseract), with
   the deterministic engine as fallback.
3. **Stage 2 — operate:** model-driven navigation / flows (not just reading).
4. **Stage 3 — command front:** voice/text commands driving it (local, specialized).

## Reproduce

`scratchpad/ocr_spike.py` + a venv with `rapidocr-onnxruntime` (throwaway). CPU
only; ~1 s/frame.
