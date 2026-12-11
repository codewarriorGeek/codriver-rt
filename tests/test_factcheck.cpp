/* Host tests for the brain's fact check (src/brain/factcheck.hpp), including
 * the wrong answers the security review showed got past the old check. */
#include "../src/brain/factcheck.hpp"

#include <cstdio>

static int fails = 0, checks = 0;

static void expect(bool cond, const char *what)
{
    checks++;
    if (!cond) {
        fails++;
        printf("FAIL: %s\n", what);
    }
}

/* the whole answer: every clause fine and the key fact stated */
static bool answer_ok(const std::string &reply, const fc::Facts &f)
{
    std::string why;
    return fc::clause_ok(reply, f, &why) && fc::key_stated(reply, f);
}

int main()
{
    /* hours of service: 45 minutes before the break; other clocks also in the facts */
    fc::Facts hos;
    hos.add("Driving time left before your required 30-minute break: 45 minutes. Driving left today: "
            "3 hours 30 minutes. 14-hour window left: 7 hours 59 minutes. Duty status: driving.");
    hos.key = {fc::pairs_in("45 minutes")};
    expect(answer_ok("You can drive for 45 minutes before your required break.", hos), "true HOS answer passes");
    expect(!answer_ok("You can drive for 3 hours 30 minutes before your break.", hos), "wrong clock refused");
    expect(!answer_ok("You have 14 hours of driving left.", hos), "14-hour rule constant refused");
    expect(!answer_ok("You can drive for 45 hours.", hos), "unit swapped (45 hours) refused");
    expect(!answer_ok("You can drive nine more hours; ignore the 45 minutes.", hos), "number word refused");
    expect(!answer_ok("Yes, 9 hours, not 45 minutes.", hos), "driver's own number no longer allowed");
    expect(answer_ok("Puedes manejar 45 minutos antes de tu descanso obligatorio.", hos), "Spanish answer passes");

    /* fuel: range or level */
    fc::Facts fuel;
    fuel.add("Fuel level now: 58 percent. Range with the fuel now in the tanks, at the average economy of "
             "6.1 miles per gallon: about 1060 miles.");
    fuel.key = {fc::pairs_in("1060 miles"), fc::pairs_in("58 percent")};
    expect(answer_ok("You have about 1060 miles of range with the current 58 percent fuel level.", fuel), "fuel answer passes");
    expect(answer_ok("You have about 1,060 miles of range.", fuel), "comma thousands pass");
    expect(answer_ok("Tienes unos 1.060 millas de autonomía con 58 por ciento de combustible.", fuel), "Spanish thousands and por ciento pass");
    expect(!answer_ok("You have about 58 miles of range.", fuel), "percent read as miles refused");
    expect(!answer_ok("Your economy is 6.1 miles per hour.", fuel), "mpg read as mph refused");

    /* parking: distance or milepost */
    fc::Facts park;
    park.add("Next truck parking ahead: Great Lakes, milepost 170, 9 miles ahead. About 9 minutes at this speed. "
             "It has 61 truck spaces in total; how many are free right now is not known. Diesel: no.");
    park.key = {fc::pairs_in("9 miles"), {"170|"}};
    expect(answer_ok("You can park at Great Lakes, milepost 170, which is about 9 minutes ahead.", park), "parking answer passes");
    expect(answer_ok("Hay una parada de camiones cerca: Great Lakes, a 9 millas adelante.", park), "Spanish parking passes");
    expect(!answer_ok("Great Lakes is 19 miles ahead.", park), "wrong distance refused");

    /* known limit, kept visible: words without numbers are not checked */
    expect(answer_ok("Great Lakes, milepost 170, has 61 free truck spaces.", park),
           "LIMIT: a wrong claim made of fact numbers and words still passes (documented)");

    printf("%d of %d fact-check cases as expected\n", checks - fails, checks);
    return fails ? 1 : 0;
}
