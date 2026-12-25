/* The countries' names of prefix_tab.c's places, in its order, for a
 * callsign's country (prefix.h prefix_country): plain English names,
 * written for this file; the ISO codes they stand for are in prefix_tab.c's
 * comments. A place added there (tools/mkprefix.py) needs its name here:
 * tests/test_prefix.c counts them, and a few it knows. */
#include "prefix.h"

const char *const prefix_names[] = {
    "Andorra", "United Arab Emirates", "Afghanistan", "Antigua and Barbuda", "Alaska", "Albania", "Armenia",
    "Angola", "Argentina", "Austria",
    [10 ... 20] = "Australia",
    [21] = "Aruba", "Azerbaijan", "Azores", "Bosnia and Herzegovina", "Balearic Islands", "Barbados",
    "Bangladesh", "Belgium", "Burkina Faso", "Bulgaria", "Bahrain", "Burundi", "Benin", "Bermuda", "Brunei",
    "Bolivia", "Brazil", "Bahamas", "Bhutan", "Botswana", "Belarus", "Belize",
    [43 ... 53] = "Canada",
    [54] = "DR Congo", "Central African Republic", "Congo", "Switzerland", "Ivory Coast", "Cook Islands",
    "Chile", "Cameroon", "China", "Colombia", "Costa Rica", "Cuba", "Cape Verde", "Cyprus", "Czechia",
    "Germany", "Djibouti", "Denmark", "Dominica", "Dominican Republic", "Algeria", "Ecuador", "Estonia",
    "Egypt", "Eritrea", "Spain", "Ethiopia", "Finland", "Fiji", "Falkland Islands", "Micronesia",
    "Faroe Islands", "France", "Gabon", "United Kingdom", "Grenada", "Georgia", "Ghana", "Gibraltar",
    "Greenland", "Gambia", "Guinea", "Equatorial Guinea", "Greece", "Guatemala", "Guam", "Guinea-Bissau",
    "Guyana", "Hawaii", "Hong Kong", "Honduras", "Croatia", "Haiti", "Hungary", "Canary Islands", "Indonesia",
    "Ireland", "Israel", "India", "Iraq", "Iran", "Iceland", "Italy", "Jamaica", "Jordan", "Japan", "Kenya",
    "Kyrgyzstan", "Cambodia", "Kiribati", "Comoros", "Saint Kitts and Nevis", "North Korea", "South Korea",
    "Kuwait", "Kazakhstan", "Laos", "Lebanon", "Saint Lucia", "Liechtenstein", "Sri Lanka", "Liberia",
    "Lesotho", "Lithuania", "Luxembourg", "Latvia", "Libya", "Morocco", "Madeira", "Monaco", "Moldova",
    "Montenegro", "Madagascar", "Marshall Islands", "North Macedonia", "Mali", "Myanmar", "Mongolia",
    "Mauritania", "Malta", "Mauritius", "Maldives", "Malawi", "Mexico", "Malaysia", "Mozambique", "Namibia",
    "Niger", "Nigeria", "Nicaragua", "Netherlands", "Newfoundland, Canada", "Labrador, Canada", "Norway",
    "Nepal", "Nauru", "Niue", "New Zealand", "Oman", "Panama", "Peru", "Prince Edward I., Canada",
    "Papua New Guinea", "Philippines", "Pakistan", "Poland", "Puerto Rico", "Palestine", "Portugal", "Palau",
    "Paraguay", "Qatar", "Romania", "Serbia", "Russia", "Rwanda", "Saudi Arabia", "Sardinia", "Solomon Islands",
    "Seychelles", "Sudan", "Sweden", "Singapore", "Slovenia", "Sicily", "Slovakia", "Sierra Leone",
    "San Marino", "Senegal", "Somalia", "Suriname", "South Sudan", "Sao Tome and Principe", "El Salvador",
    "Syria", "Eswatini", "Chad", "Togo", "Thailand", "Tajikistan", "Timor-Leste", "Turkmenistan", "Tunisia",
    "Tonga", "Turkey", "Trinidad and Tobago", "Tuvalu", "Taiwan", "Tanzania", "Ukraine", "Uganda",
    [225 ... 235] = "United States",
    [236] = "Uruguay", "Uzbekistan", "Saint Vincent", "Venezuela", "Vietnam", "Vanuatu", "Samoa", "Yemen",
    "Yukon, Canada", "South Africa", "Zambia", "Zimbabwe",
};

const int prefix_n_names = sizeof prefix_names / sizeof prefix_names[0];

const char *prefix_country(const char *call)
{
    int place = prefix_place_of(call);

    return place >= 0 && place < prefix_n_names ? prefix_names[place] : 0;
}
