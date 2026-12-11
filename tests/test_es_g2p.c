/* Spanish text to Piper phonemes (src/ttsd/es_g2p.c).
 *
 *   test_es_g2p            run the checks
 *   test_es_g2p --normalize  numbers to words for each stdin line
 *   test_es_g2p --print    phonemize each stdin line, print the IPA (used by
 *                          tools/spanish/check_g2p.py to compare with espeak-ng)
 *
 * Expected strings are espeak-ng 1.52 "es-419" output (with stress, sentence
 * mode), the voice es_MX-ald-medium was trained with. */
#include <stdio.h>
#include <string.h>

#include "../src/ttsd/es_g2p.h"
#include "../src/ttsd/resample.h"

#include <math.h>

static int fails, checks;

static void ipa(const char *text, char *out, size_t sz, int *nsent)
{
    int32_t cps[2048], lens[32];
    int n = es_phonemize(text, cps, 2048, lens, 32, nsent);
    size_t k = 0;
    int s = 0, end = *nsent ? lens[0] : n;
    for (int i = 0; i < n && k + 4 < sz; i++) {
        if (i == end && s + 1 < *nsent) { /* sentences are separate; show them joined by a space */
            out[k++] = ' ';
            end += lens[++s];
        }
        unsigned c = (unsigned)cps[i];
        if (c < 0x80) {
            out[k++] = (char)c;
        } else if (c < 0x800) {
            out[k++] = (char)(0xC0 | (c >> 6));
            out[k++] = (char)(0x80 | (c & 0x3F));
        } else {
            out[k++] = (char)(0xE0 | (c >> 12));
            out[k++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[k++] = (char)(0x80 | (c & 0x3F));
        }
    }
    out[k] = '\0';
}

static void check_norm(const char *in, const char *want)
{
    char got[512];
    es_normalize(in, got, sizeof got);
    checks++;
    if (strcmp(got, want)) {
        fails++;
        printf("FAIL normalize \"%s\"\n  got  \"%s\"\n  want \"%s\"\n", in, got, want);
    }
}

static void check_ipa(const char *in, const char *want, int want_sent)
{
    char got[4096];
    int ns = 0;
    ipa(in, got, sizeof got, &ns);
    checks++;
    if (strcmp(got, want) || ns != want_sent) {
        fails++;
        printf("FAIL phonemize \"%s\"\n  got  \"%s\" (%d sentences)\n  want \"%s\" (%d)\n", in, got, ns, want,
               want_sent);
    }
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--normalize")) {
        char line[2048], out[8192];
        while (fgets(line, sizeof line, stdin)) {
            line[strcspn(line, "\n")] = '\0';
            es_normalize(line, out, sizeof out);
            printf("%s\n", out);
        }
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--print")) {
        char line[2048], out[8192];
        while (fgets(line, sizeof line, stdin)) {
            line[strcspn(line, "\n")] = '\0';
            int ns;
            ipa(line, out, sizeof out, &ns);
            printf("%s\n", out);
        }
        return 0;
    }

    /* numbers, percent and units as words */
    check_norm("2 horas y 30 minutos", "dos horas y treinta minutos");
    check_norm("1 hora", "una hora");
    check_norm("1 minuto", "un minuto");
    check_norm("21 minutos", "veintiún minutos");
    check_norm("21 horas", "veintiuna horas");
    check_norm("el 58% del tanque", "el cincuenta y ocho por ciento del tanque");
    check_norm("1,060 millas", "mil sesenta millas");
    check_norm("1.060 millas", "mil sesenta millas");
    check_norm("unas 2,5 horas", "unas dos coma cinco horas");
    check_norm("6.6 millas por galón", "seis punto seis millas por galón");
    check_norm("a 62 mph.", "a sesenta y dos millas por hora.");
    check_norm("200 millas", "doscientas millas");
    check_norm("el kilómetro 170", "el kilómetro ciento setenta");
    check_norm("101", "ciento uno");
    check_norm("100 km", "cien kilómetros");
    check_norm("1500 rpm", "mil quinientas revoluciones por minuto");
    check_norm("123456", "ciento veintitrés mil cuatrocientos cincuenta y seis");
    check_norm("2000000", "dos millones");
    check_norm("0", "cero");

    /* sentences, as espeak-ng says them */
    check_ipa("Puedes manejar dos horas y treinta minutos antes de tu descanso obligatorio.",
              "pwˈeðes mˌanexˈaɾ ðˈos ˈoɾas i tɾˈeɪnta minˈutos ˈantes ðe tu ðeskˈanso ˌoβliɣatˈoɾjo.", 1);
    check_ipa("Vas a 62 millas por hora.", "bˈas a sesˈɛnta i ðˈos mˈijjas poɾ ˈoɾa.", 1);
    check_ipa("Tienes unas 1,060 millas de autonomía con 58% de combustible.",
              "tjˈenes ˈunas mˈil sesˈɛnta mˈijjas ðe ˌaʊtonomˈia kon sinkwˈɛnta i ˈotʃo poɾ sjˈɛnto ðe "
              "kˌombustˈiβle.", 1);
    check_ipa("Antes preguntaste por el tiempo de manejo. Hoy puedes manejar una hora.",
              "ˈantes pɾˌeɣuntˈaste poɾ el tjˈempo ðe manˈexo. ˈoɪ pwˈeðes mˌanexˈaɾ ˈuna ˈoɾa.", 2);
    check_ipa("El camión no reporta problemas, y la llanta está bien.",
              "el kamjˈon nˈo repˈoɾta pɾoβlˈemas, i la ʝˈanta estˈa βjˈen.", 1);
    check_ipa("¿Dónde está la siguiente parada?", "dˈonde estˈa la siɣjˈɛnte paɾˈaða?", 1);
    check_ipa("Un beso, un poco, en Madrid", "ˈum bˈeso, ˈum pˈoko, en maðɾˈid.", 1);
    check_ipa("Mayo ayer calle muy estoy rey", "mˈaʝo aʝˈeɾ kˈajje mˈuj estˈoɪ rˈeɪ.", 1);
    /* English place names from the parking table */
    check_ipa("Great Lakes, a 9 millas, y luego Brady's Leap.",
              "ɡɾˈeɪt lˈeɪks, a nwˈeβe mˈijjas, i lwˈeɣo bɾˈeɪðis lˈip.", 1);

    /* 22,050 Hz to 24,000 Hz: a 1 kHz tone stays a 1 kHz tone at the same level */
    {
        static float in[22050], out[24100];
        const double pi = 3.14159265358979323846;
        for (int i = 0; i < 22050; i++)
            in[i] = (float)(0.5 * sin(2 * pi * 1000.0 * i / 22050.0));
        size_t m = resample_len(22050, 22050, 24000);
        resample(in, 22050, 22050, out, 24000);
        double err = 0;
        for (size_t k = 100; k + 100 < m; k++)
            err = fmax(err, fabs(out[k] - 0.5 * sin(2 * pi * 1000.0 * (double)k / 24000.0)));
        checks++;
        if (m != 24000 || err > 0.002) {
            fails++;
            printf("FAIL resample: %zu samples, max error %.5f\n", m, err);
        }
    }

    printf("%d tests, %d failed checks\n", checks, fails);
    return fails ? 1 : 0;
}
