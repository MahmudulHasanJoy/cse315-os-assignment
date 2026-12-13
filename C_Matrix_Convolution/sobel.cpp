/*
 * ============================================================================
 * Problem C: Multi-Threaded Matrix Convolution (Edge Detection Filter)
 * CSE315 / CSC413 Design of Operating Systems, Programming Assignment Autumn 2026
 * Adapted for Kali Linux (VMware) by student
 * ============================================================================
 *
 * WHAT THIS PROGRAM DOES
 * ----------------------
 * It finds the edges in a grayscale image with a 3x3 convolution kernel
 * (Sobel by default, Laplacian with -k laplacian), using T threads.
 *
 * The image is H rows x W columns of uint8_t pixels (0 = black, 255 = white).
 * It is stored as ONE flat 1D array: pixel (row r, column c) is at
 * index r * W + c. A flat array is one contiguous block of memory, which is
 * faster for the CPU cache than an array of row pointers.
 *
 * CONVOLUTION IN ONE PICTURE
 * --------------------------
 * For every pixel we look at its 3x3 neighbourhood, multiply each neighbour
 * by the matching number in the kernel and add everything up:
 *
 * neighbourhood Sobel Gx Sobel Gy
 * a b c -1 0 +1 -1 -2 -1
 * d e f -2 0 +2 0 0 0
 * g h i -1 0 +1 +1 +2 +1
 *
 * Gx = (c + 2f + i) - (a + 2d + g) -> strength of a VERTICAL edge
 * Gy = (g + 2h + i) - (a + 2b + c) -> strength of a HORIZONTAL edge
 * out = clamp(|Gx| + |Gy|, 0, 255)
 *
 * |Gx| + |Gy| is the usual fast approximation of sqrt(Gx^2 + Gy^2).
 * The result can be bigger than 255 (up to 2040), so it is CLAMPED to
 * [0, 255] to fit back into one byte.
 *
 * Border pixels (row 0, row H-1, column 0, column W-1) do not have 8
 * neighbours, so they are not filtered and stay 0 (black).
 *
 * WHY NO MUTEX IS NEEDED (zero-lock data partitioning)
 * ----------------------------------------------------
 * A data race needs two threads touching the SAME memory, and at least one
 * of them WRITING. Here:
 * - The input image is only READ by every thread. Reading shared data that
 * nobody changes is always safe.
 * - Each thread WRITES only the output rows of its own strip. Strips do not
 * overlap, so no two threads ever write the same byte.
 * So there is no shared data that is written by more than one thread, and no
 * lock is needed. The only synchronisation is join() at the end, which waits
 * until every thread has finished.
 *
 * rows 1 .. H-2 (the interior) are split into T strips:
 * thread 0 : rows 1 .. Y
 * thread 1 : rows Y+1 .. Z
 * ...
 * thread T-1 : the rest, INCLUDING the remainder rows
 *
 * BUILD / RUN
 * -----------
 * make
 * ./sobel synthetic 4096 x 4096 image, benchmark 1..8 threads
 * ./sobel -t 4 one run with 4 threads
 * ./sobel -i photo.pgm -o edges.pgm filter a real image (binary PGM, P5)
 * ./sobel -k laplacian use the Laplacian kernel instead
 * ./sobel -s 8192x8192 -r 5 bigger image, 5 repetitions per thread count
 *
 * OPTIONS
 * -i FILE input image (binary PGM "P5"); default: generated test image
 * -o FILE write the edge image as PGM (default: edges.pgm)
 * -s HxW size of the generated image (default 4096x4096)
 * -t T run with exactly T threads (no benchmark)
 * -m MAX benchmark 1..MAX threads (default 8)
 * -r R repetitions per thread count; the best time is used (default 5)
 * -k KERNEL sobel | laplacian (default sobel)
 * ============================================================================
 */

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using std::size_t;

/* A grayscale image: H rows, W columns, pixels in one flat vector. */
struct Image {
 int H = 0, W = 0;
 std::vector<uint8_t> px; // size H * W, row-major
 uint8_t at(int r, int c) const { return px[(size_t)r * W + c]; }
};

enum class Kernel { Sobel, Laplacian };

/* -------------------------------------------------------------------------
 * The convolution for ONE strip of rows: [row_begin, row_end] inclusive.
 * This is the function every thread runs. It reads `in` and writes only
 * rows row_begin..row_end of `out`.
 *
 * `in` is passed as const: the compiler would stop us from writing to it,
 * which documents (and enforces) that the input is read-only.
 * ----------------------------------------------------------------------- */
static void convolve_rows(const Image &in, Image &out, int row_begin, int row_end, Kernel k)
{
 const int W = in.W;
 const uint8_t *src = in.px.data();
 uint8_t *dst = out.px.data();

 for (int r = row_begin; r <= row_end; r++) {
 // Pointers to the row above, this row and the row below.
 const uint8_t *up = src + (size_t)(r - 1) * W;
 const uint8_t *mid = src + (size_t)r * W;
 const uint8_t *dn = src + (size_t)(r + 1) * W;
 uint8_t *o = dst + (size_t)r * W;

 for (int c = 1; c < W - 1; c++) {
 // a b c up [c-1] up [c] up [c+1]
 // d e f = mid[c-1] mid[c] mid[c+1]
 // g h i dn [c-1] dn [c] dn [c+1]
 int a = up[c - 1], b = up[c], cc = up[c + 1];
 int d = mid[c - 1], e = mid[c], f = mid[c + 1];
 int g = dn[c - 1], h = dn[c], i = dn[c + 1];

 int v;
 if (k == Kernel::Sobel) {
 int gx = (cc + 2 * f + i) - (a + 2 * d + g);
 int gy = (g + 2 * h + i) - (a + 2 * b + cc);
 v = std::abs(gx) + std::abs(gy);
 } else {
 // Laplacian kernel 0 1 0
 // 1 -4 1
 // 0 1 0
 // It reacts to any fast change of brightness in any direction.
 v = std::abs(b + d + f + h - 4 * e);
 }
 o[c] = (uint8_t)std::clamp(v, 0, 255); // clamp to [0, 255]
 }
 }
}

/* -------------------------------------------------------------------------
 * Split the interior rows 1..H-2 into T strips and run one thread per strip.
 *
 * rows = H - 2 number of interior rows
 * per = rows / T rows per thread (rounded down)
 * thread i : rows 1 + i*per .. i*per + per (for i < T-1)
 * thread T-1: rows 1 + (T-1)*per .. H-2 (gets the remainder)
 *
 * Returns the elapsed time in milliseconds. Only the threaded part is timed,
 * not allocating memory or reading files.
 * ----------------------------------------------------------------------- */
static double run_filter(const Image &in, Image &out, int T, Kernel k, bool show_split)
{
 const int rows = in.H - 2;
 if (T > rows) T = rows; // never more threads than rows
 const int per = rows / T;

 std::vector<std::thread> threads;
 threads.reserve(T);

 auto t0 = std::chrono::steady_clock::now();
 for (int i = 0; i < T; i++) {
 int begin = 1 + i * per;
 int end = (i == T - 1) ? in.H - 2 : begin + per - 1; // remainder -> last thread
 if (show_split)
 std::printf(" thread %d: rows %5d .. %5d (%d rows)\n", i, begin, end, end - begin + 1);
 // std::cref / std::ref pass the images by reference (no copy).
 threads.emplace_back(convolve_rows, std::cref(in), std::ref(out), begin, end, k);
 }
 for (auto &t : threads) t.join(); // wait for all strips: the only synchronisation
 auto t1 = std::chrono::steady_clock::now();

 return std::chrono::duration<double, std::milli>(t1 - t0).count();
}

/* -------------------------------------------------------------------------
 * Test image: background gradient + shapes, so there are clear edges.
 * ----------------------------------------------------------------------- */
static Image make_test_image(int H, int W)
{
 Image img;
 img.H = H; img.W = W;
 img.px.resize((size_t)H * W);
 for (int r = 0; r < H; r++) {
 for (int c = 0; c < W; c++) {
 int v = 40 + (c * 60) / W; // soft gradient
 int dr = r - H / 2, dc = c - W / 2, R = std::min(H, W) / 4;
 if ((long)dr * dr + (long)dc * dc < (long)R * R) v = 200; // big circle
 if (r > H / 10 && r < H / 4 && c > W / 10 && c < W / 3) v = 120; // rectangle
 if ((r / std::max(1, H / 16) + c / std::max(1, W / 16)) % 2 == 0 && r > 3 * H / 4 && c > 3 * W / 4)
 v = 255; // checkerboard corner
 img.px[(size_t)r * W + c] = (uint8_t)v;
 }
 }
 return img;
}

/* -------------------------------------------------------------------------
 * Binary PGM ("P5") files: the simplest grayscale image format.
 * P5\n \n255\n<width*height raw bytes>
 * Any image can be converted to it, e.g.: magick photo.jpg -colorspace gray photo.pgm
 * ----------------------------------------------------------------------- */
static void skip_space_and_comments(std::istream &f)
{
 while (true) {
 int ch = f.peek();
 if (ch == '#') { std::string line; std::getline(f, line); }
 else if (std::isspace(ch)) f.get();
 else break;
 }
}

static Image read_pgm(const std::string &path)
{
 std::ifstream f(path, std::ios::binary);
 if (!f) throw std::runtime_error("cannot open " + path);
 std::string magic;
 f >> magic;
 if (magic != "P5") throw std::runtime_error(path + ": only binary PGM (P5) is supported");
 Image img;
 int maxval;
 skip_space_and_comments(f); f >> img.W;
 skip_space_and_comments(f); f >> img.H;
 skip_space_and_comments(f); f >> maxval;
 f.get(); // the single whitespace after maxval
 if (maxval != 255 || img.W < 3 || img.H < 3)
 throw std::runtime_error(path + ": need 8-bit image of at least 3x3");
 img.px.resize((size_t)img.H * img.W);
 f.read(reinterpret_cast<char *>(img.px.data()), (std::streamsize)img.px.size());
 if (!f) throw std::runtime_error(path + ": file is too short");
 return img;
}

static void write_pgm(const std::string &path, const Image &img)
{
 std::ofstream f(path, std::ios::binary);
 if (!f) throw std::runtime_error("cannot write " + path);
 f << "P5\n" << img.W << " " << img.H << "\n255\n";
 f.write(reinterpret_cast<const char *>(img.px.data()), (std::streamsize)img.px.size());
}

static Image blank_like(const Image &in)
{
 Image out;
 out.H = in.H; out.W = in.W;
 out.px.assign(in.px.size(), 0); // borders stay 0
 return out;
}

static void usage(const char *prog)
{
 std::fprintf(stderr,
 "usage: %s [-i in.pgm] [-o out.pgm] [-s HxW] [-t T | -m MAX] [-r R] [-k sobel|laplacian]\n", prog);
 std::exit(1);
}

int main(int argc, char *argv[])
{
 std::string in_path, out_path = "edges.pgm";
 int H = 4096, W = 4096, fixed_T = 0, max_T = 8, reps = 5;
 Kernel kernel = Kernel::Sobel;

 for (int a = 1; a < argc; a++) {
 std::string opt = argv[a];
 auto next = [&]() -> std::string { if (a + 1 >= argc) usage(argv[0]); return argv[++a]; };
 if (opt == "-i") in_path = next();
 else if (opt == "-o") out_path = next();
 else if (opt == "-s") { if (std::sscanf(next().c_str(), "%dx%d", &H, &W) != 2) usage(argv[0]); }
 else if (opt == "-t") fixed_T = std::atoi(next().c_str());
 else if (opt == "-m") max_T = std::atoi(next().c_str());
 else if (opt == "-r") reps = std::atoi(next().c_str());
 else if (opt == "-k") {
 std::string k = next();
 if (k == "sobel") kernel = Kernel::Sobel;
 else if (k == "laplacian") kernel = Kernel::Laplacian;
 else usage(argv[0]);
 } else usage(argv[0]);
 }
 if (H < 3 || W < 3 || reps < 1 || max_T < 1 || fixed_T < 0) usage(argv[0]);

 try {
 Image in = in_path.empty() ? make_test_image(H, W) : read_pgm(in_path);
 const char *kname = kernel == Kernel::Sobel ? "Sobel" : "Laplacian";
 std::printf("Image: %d x %d (%s), kernel: %s, hardware threads: %u\n",
 in.H, in.W, in_path.empty() ? "generated" : in_path.c_str(), kname,
 std::thread::hardware_concurrency());

 // Save the generated test image so the input and the output can be compared.
 if (in_path.empty()) write_pgm("input.pgm", in);

 if (fixed_T > 0) {
 // ---- single run with T threads ----
 Image out = blank_like(in);
 std::printf("Running with %d thread(s):\n", fixed_T);
 double ms = run_filter(in, out, fixed_T, kernel, true);
 write_pgm(out_path, out);
 std::printf("Time: %.2f ms. Output written to %s\n", ms, out_path.c_str());
 return 0;
 }

 // ---- benchmark 1..max_T threads ----
 // Reference result with 1 thread; every other run must give the SAME bytes.
 Image ref = blank_like(in);
 run_filter(in, ref, 1, kernel, false);
 write_pgm(out_path, ref);

 std::printf("\nStrip split for %d threads (interior rows 1..%d):\n", max_T, in.H - 2);
 {
 Image tmp = blank_like(in);
 run_filter(in, tmp, max_T, kernel, true);
 }

 std::printf("\nBenchmark (best of %d runs each):\n", reps);
 std::printf(" %-8s %-12s %-9s %-11s %s\n", "threads", "time (ms)", "speedup", "efficiency", "output");
 double t1 = 0;
 for (int T = 1; T <= max_T; T++) {
 double best = 1e300;
 bool same = true;
 for (int r = 0; r < reps; r++) {
 Image out = blank_like(in);
 best = std::min(best, run_filter(in, out, T, kernel, false));
 same = same && (out.px == ref.px); // byte-for-byte check
 }
 if (T == 1) t1 = best;
 double speedup = t1 / best;
 std::printf(" %-8d %-12.2f %-9.2f %8.0f%% %s\n",
 T, best, speedup, speedup / T * 100.0, same ? "identical" : "DIFFERENT!");
 }
 std::printf("\nEdge image written to %s%s\n", out_path.c_str(),
 in_path.empty() ? " (input saved as input.pgm)" : "");
 } catch (const std::exception &e) {
 std::fprintf(stderr, "error: %s\n", e.what());
 return 1;
 }
 return 0;
}