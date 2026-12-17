#include "units.h"

enum { LENGTH, MASS, VOLUME = 3, SPEED, AREA, DATA, TIME, ENERGY, POWER, PRESSURE, ANGLE };

/* Exact by definition: the international yard and pound of 1959, the US gallon of 231 cubic
 * inches, standard gravity, the standard atmosphere and the thermochemical calorie. */
#define INCH    0.0254
#define MILE    (5280 * 12 * INCH)
#define POUND   0.45359237
#define GALLON  (231 * INCH * INCH * INCH * 1000)
#define GRAVITY 9.80665
#define PI      3.14159265358979323846

#define SYMBOL(size, names, kind, group)           {size, 0, names, NULL, 0, kind, group}
#define WORD(size, names, name, part, kind, group) {size, 0, names, name, part, kind, group}

const unit_t UNITS[] = {
    WORD(1852, "nmi NM", text_nautical_mile, TEXT_NAUTICAL_MILE_PART, LENGTH, OTHER),
    SYMBOL(1000,
           "km kilometr kilometra kilometry kilometrów kilometre kilometres kilometer kilometers",
           LENGTH, METRIC),
    WORD(MILE, "mi mile miles mila mil milę mili", text_mile, TEXT_MILE_PART, LENGTH, US),
    SYMBOL(1, "m metr metra metry metrów metre metres meter meters", LENGTH, METRIC),
    WORD(36 * INCH, "yd yard yards jard jarda jardy jardów", text_yard, TEXT_YARD_PART, LENGTH,
         US | RARE),
    WORD(12 * INCH, "ft foot feet stopa stopy stóp stopę", text_foot, TEXT_FOOT_PART, LENGTH, US),
    WORD(INCH, "in inch inches cale cali cala calu", text_inch, TEXT_INCH_PART, LENGTH, US),
    SYMBOL(0.01,
           "cm centymetr centymetra centymetry centymetrów centimetre centimetres centimeter "
           "centimeters",
           LENGTH, METRIC),
    SYMBOL(0.001,
           "mm milimetr milimetra milimetry milimetrów millimetre millimetres millimeter "
           "millimeters",
           LENGTH, METRIC),

    SYMBOL(1000, "t tona tony ton tonę tonne tonnes tons", MASS, METRIC),
    SYMBOL(1, "kg kilogram kilograma kilogramy kilogramów kilograms kilo", MASS, METRIC),
    WORD(POUND, "lb lbs pound pounds funt funta funty funtów", text_pound, TEXT_POUND_PART, MASS,
         US),
    SYMBOL(0.01, "dag deko dekagram dekagramy dekagramów", MASS, METRIC | RARE),
    WORD(POUND / 16, "oz ounce ounces uncja uncje uncji uncję", text_ounce, TEXT_OUNCE_PART, MASS,
         US),
    SYMBOL(0.001, "g gram grama gramy gramów grams", MASS, METRIC),
    SYMBOL(0.000001, "mg miligram miligrama miligramy miligramów milligram milligrams", MASS,
           METRIC),

    /* In kelvins. */
    {1, 273.15, "°C C celsius celsjusza", NULL, 0, TEMPERATURE, METRIC},
    {1, 0, "K kelvin kelvins kelwin kelwina kelwiny kelwinów", NULL, 0, TEMPERATURE, OTHER},
    {5.0 / 9, 459.67 * (5.0 / 9), "°F F fahrenheit fahrenheita", NULL, 0, TEMPERATURE, US},

    /* In litres. */
    SYMBOL(1000, "m³ m3", VOLUME, METRIC),
    WORD(GALLON, "gal gallon gallons galon galona galony galonów", text_gallon, TEXT_GALLON_PART,
         VOLUME, US),
    SYMBOL(1, "l L litr litra litry litrów litre litres liter liters", VOLUME, METRIC),
    WORD(GALLON / 4, "qt quart quarts kwarta kwarty kwart kwartę", text_quart, TEXT_QUART_PART,
         VOLUME, US),
    WORD(GALLON / 8, "pt pint pints pinta pinty pintę", text_pint, TEXT_PINT_PART, VOLUME, US),
    WORD(0.25, "szklanka szklanki szklanek szklankę", text_metric_cup, TEXT_METRIC_CUP_PART, VOLUME,
         OTHER),
    WORD(GALLON / 16, "cup cups", text_cup, TEXT_CUP_PART, VOLUME, US),
    WORD(GALLON / 128, "floz", text_fluid_ounce, TEXT_FLUID_OUNCE_PART, VOLUME, US),
    SYMBOL(0.001,
           "ml mL cm³ cm3 mililitr mililitra mililitry mililitrów millilitre millilitres "
           "milliliter milliliters",
           VOLUME, METRIC),

    /* In metres per second. */
    SYMBOL(1, "m/s", SPEED, OTHER),
    WORD(1852 / 3600.0, "kn kt knot knots węzeł węzła węzły węzłów", text_knot, TEXT_KNOT_PART,
         SPEED, OTHER),
    SYMBOL(MILE / 3600, "mph mi/h", SPEED, US),
    SYMBOL(1 / 3.6, "km/h kmh kph", SPEED, METRIC),

    SYMBOL(1000000, "km² km2", AREA, METRIC),
    SYMBOL(MILE *MILE, "mi² mi2 sqmi", AREA, US),
    SYMBOL(10000, "ha hektar hektara hektary hektarów hectare hectares", AREA, METRIC),
    WORD(4840 * 36 * INCH * 36 * INCH, "ac acre acres akr akra akry akrów", text_acre,
         TEXT_ACRE_PART, AREA, US),
    SYMBOL(100, "a ar ara ary arów", AREA, METRIC | RARE),
    SYMBOL(1, "m² m2", AREA, METRIC),
    SYMBOL(144 * INCH * INCH, "ft² ft2 sqft", AREA, US),
    SYMBOL(INCH *INCH, "in² in2 sqin", AREA, US),
    SYMBOL(0.0001, "cm² cm2", AREA, METRIC),

    /* In bytes. Binary sizes are the other group, so each goes to the other. */
    SYMBOL(1099511627776.0, "TiB", DATA, US),
    SYMBOL(1e12, "TB", DATA, METRIC),
    SYMBOL(1073741824, "GiB", DATA, US),
    SYMBOL(1e9, "GB gigabajt gigabajty gigabajtów gigabyte gigabytes", DATA, METRIC),
    SYMBOL(1.25e8, "Gb", DATA, METRIC),
    SYMBOL(1048576, "MiB", DATA, US),
    SYMBOL(1e6, "MB megabajt megabajty megabajtów megabyte megabytes", DATA, METRIC),
    SYMBOL(125000, "Mb", DATA, METRIC),
    SYMBOL(1024, "KiB kiB", DATA, US),
    SYMBOL(1000, "kB KB kilobajt kilobajty kilobajtów kilobyte kilobytes", DATA, METRIC),
    SYMBOL(125, "kb", DATA, METRIC),
    SYMBOL(1, "B bajt bajta bajty bajtów byte bytes", DATA, METRIC),
    SYMBOL(0.125, "b bit bita bity bitów bits", DATA, METRIC),

    /* In seconds. A year has 365.25 days. */
    WORD(31557600, "yr year years rok roku lata lat", text_year, TEXT_YEAR_PART, TIME, METRIC),
    WORD(604800, "wk week weeks tydzień tygodnia tygodnie tygodni", text_week, TEXT_WEEK_PART, TIME,
         METRIC),
    WORD(86400, "d day days dzień dnia dni doba doby", text_day, TEXT_DAY_PART, TIME, METRIC),
    SYMBOL(3600, "h hr hour hours godz godzina godziny godzin godzinę", TIME, METRIC),
    SYMBOL(60, "min minute minutes minuta minuty minut minutę", TIME, METRIC),
    SYMBOL(1, "s sec second seconds sekunda sekundy sekund sekundę", TIME, METRIC),
    SYMBOL(0.001, "ms millisecond milliseconds milisekunda milisekundy milisekund", TIME, METRIC),

    /* In joules. */
    SYMBOL(3600000, "kWh", ENERGY, OTHER),
    SYMBOL(1000000, "MJ", ENERGY, METRIC),
    SYMBOL(3600, "Wh", ENERGY, OTHER),
    SYMBOL(4184, "kcal Cal kilokaloria kilokalorie kilokalorii kilocalorie kilocalories", ENERGY,
           US),
    SYMBOL(1055.05585262, "BTU Btu", ENERGY, US),
    SYMBOL(1000, "kJ", ENERGY, METRIC),
    SYMBOL(4.184, "cal kaloria kalorie kalorii calorie calories", ENERGY, US),
    SYMBOL(1, "J joule joules dżul dżula dżule dżuli", ENERGY, METRIC),

    /* In watts. A horsepower lifts 550 pounds by a foot in a second, the metric one 75 kg by a
     * metre. */
    SYMBOL(1000000, "MW", POWER, METRIC),
    SYMBOL(1000, "kW kilowat kilowaty kilowatów kilowatt kilowatts", POWER, METRIC),
    SYMBOL(550 * 12 * INCH * POUND * GRAVITY, "hp", POWER, US),
    WORD(75 * GRAVITY, "KM PS", text_metric_hp, TEXT_METRIC_HP_PART, POWER, OTHER),
    SYMBOL(1, "W wat wata waty watów watt watts", POWER, METRIC),

    /* In pascals. */
    SYMBOL(101325, "atm", PRESSURE, OTHER),
    SYMBOL(100000, "bar", PRESSURE, METRIC),
    SYMBOL(POUND *GRAVITY / (INCH * INCH), "psi", PRESSURE, US),
    SYMBOL(1000, "kPa", PRESSURE, METRIC),
    SYMBOL(133.322387415, "mmHg", PRESSURE, OTHER),
    SYMBOL(100, "hPa mbar", PRESSURE, METRIC),
    SYMBOL(1, "Pa paskal paskale paskali pascal pascals", PRESSURE, METRIC),

    /* In degrees. */
    WORD(360, "turn turns obrót obrotu obroty obrotów", text_turn, TEXT_TURN_PART, ANGLE,
         METRIC | RARE),
    SYMBOL(180 / PI, "rad radian radians radiana radiany radianów", ANGLE, METRIC),
    SYMBOL(1, "° deg degree degrees stopień stopnia stopnie stopni", ANGLE, METRIC),
    SYMBOL(0.9, "grad gon", ANGLE, METRIC | RARE),
};

const int UNIT_COUNT = sizeof UNITS / sizeof *UNITS;

const uint8_t KIND_NAMES[KINDS] = {
    TEXT_LENGTH, TEXT_MASS, TEXT_TEMPERATURE, TEXT_VOLUME, TEXT_SPEED,    TEXT_AREA,
    TEXT_DATA,   TEXT_TIME, TEXT_ENERGY,      TEXT_POWER,  TEXT_PRESSURE, TEXT_ANGLE,
};
