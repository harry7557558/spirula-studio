// PlyVertexReader rejects headers the file's own size cannot support.

#include "data/DatasetParser.h"

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int failures = 0;

const std::string kXyz = "property float x\nproperty float y\nproperty float z\n";

std::string ply(const std::string& format, const std::string& elements,
                const std::string& body) {
    return "ply\nformat " + format + " 1.0\n" + elements + "end_header\n" + body;
}

std::vector<double> read(const std::string& bytes) {
    PlyVertexReader reader(bytes, "test.ply");
    std::vector<double> out;
    reader.each({reader.column("x"), reader.column("y"), reader.column("z")},
                [&](const double* v) { out.insert(out.end(), v, v + 3); });
    return out;
}

// Header cases stop at the constructor: rows are never walked on a bad count.
void rejected(const char* name, const std::string& bytes, bool header = true) {
    std::printf("%s: ", name);
    std::fflush(stdout);
    try {
        if (header) PlyVertexReader(bytes, "test.ply");
        else read(bytes);
        std::printf("FAIL, accepted\n");
        failures++;
    } catch (const std::runtime_error& e) {
        std::printf("ok, %s\n", e.what());
    } catch (const std::exception& e) {
        std::printf("FAIL, %s\n", e.what());
        failures++;
    }
}

void loads(const char* name, const std::string& bytes, const std::vector<double>& want) {
    std::printf("%s: ", name);
    try {
        const bool same = read(bytes) == want;
        std::printf(same ? "ok\n" : "FAIL, wrong points\n");
        failures += !same;
    } catch (const std::exception& e) {
        std::printf("FAIL, %s\n", e.what());
        failures++;
    }
}

}  // namespace

int main() {
    const std::string bin = "binary_little_endian";
    const std::string zeros(24, '\0');   // two binary xyz rows
    const std::vector<double> digits = {1, 2, 3, 4, 5, 6};

    loads("valid binary", ply(bin, "element vertex 2\n" + kXyz, zeros),
          std::vector<double>(6, 0.0));
    loads("valid ascii, one digit, no final newline",
          ply("ascii", "element vertex 2\n" + kXyz, "1 2 3\n4 5 6"), digits);
    loads("valid ascii after another element",
          ply("ascii", "element junk 2\nproperty float a\nelement vertex 2\n" + kXyz,
              "7\n8\n1 2 3\n4 5 6"),
          digits);
    loads("count with a plus sign", ply("ascii", "element vertex +2\n" + kXyz, "1 2 3\n4 5 6"), digits);
    loads("whole count with decimals", ply("ascii", "element vertex 2.0\n" + kXyz, "1 2 3\n4 5 6"), digits);
    loads("bad count after vertex",
          ply("ascii", "element vertex 2\n" + kXyz + "element face -1\nelement edge x\n",
              "1 2 3\n4 5 6"),
          digits);
    loads("empty cloud", ply("ascii", "element vertex 0\n" + kXyz, ""), {});

    rejected("overflowing count",
             ply(bin, "element vertex 6148914691236517206\n" + kXyz, zeros));
    rejected("negative count", ply(bin, "element vertex -1\n" + kXyz, zeros));
    rejected("fractional count", ply(bin, "element vertex 1.5\n" + kXyz, zeros));
    rejected("exponent count", ply(bin, "element vertex 1e0\n" + kXyz, zeros));
    rejected("negative count before vertex",
             ply(bin, "element junk -1000\nproperty float a\nelement vertex 2\n" + kXyz,
                 zeros));
    rejected("oversized binary count", ply(bin, "element vertex 3\n" + kXyz, zeros));
    rejected("oversized ascii count",
             ply("ascii", "element vertex 3\n" + kXyz, "1 2 3\n4 5 6"));
    rejected("oversized count, no properties",
             ply(bin, "element vertex 1000000000\n", zeros));
    rejected("truncated binary body",
             ply(bin, "element vertex 2\n" + kXyz, zeros.substr(1)));
    rejected("truncated ascii body",
             ply("ascii", "element vertex 2\n" + kXyz, "1.000000 2.000000 3.000000\n"),
             false);
    rejected("property list, no types",
             ply(bin, "element vertex 2\n" + kXyz + "element face 0\nproperty list\n",
                 zeros));
    rejected("property list, no name",
             ply(bin,
                 "element vertex 2\n" + kXyz + "element face 0\nproperty list uchar int\n",
                 zeros));
    rejected("property, no name",
             ply(bin, "element vertex 2\nproperty float\n" + kXyz, zeros));
    rejected("element, no count", ply("ascii", "element vertex\n", ""));
    rejected("element, no name", ply("ascii", "element\n", ""));
    rejected("property, bare", ply("ascii", "element vertex 0\nproperty\n", ""));

    std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
