#pragma once
// Counties and other parts of the country that people type after a town ("ashford kent", "newport wales"). The search
// file has towns only, so these are here: about the middle of each, and how far it reaches. Used to choose between
// places and never shown, so roughly right is enough.

namespace dm::search {

struct Region {
  const char* name;
  float lat, lon;
  float km;  // from the middle to its far corner, about
};

inline constexpr Region kRegions[] = {
    // England
    {"Bedfordshire", 52.05F, -0.45F, 32}, {"Berkshire", 51.45F, -1.0F, 48}, {"Buckinghamshire", 51.8F, -0.8F, 48},
    {"Cambridgeshire", 52.35F, 0.0F, 52}, {"Cheshire", 53.2F, -2.5F, 52}, {"Cornwall", 50.4F, -4.9F, 85},
    {"Cumbria", 54.6F, -2.9F, 72}, {"Derbyshire", 53.1F, -1.6F, 55}, {"Devon", 50.75F, -3.8F, 75},
    {"Dorset", 50.8F, -2.35F, 55}, {"County Durham", 54.7F, -1.8F, 50}, {"East Sussex", 50.95F, 0.3F, 48},
    {"West Sussex", 50.95F, -0.45F, 45}, {"Sussex", 50.95F, -0.1F, 80}, {"Essex", 51.8F, 0.55F, 60},
    {"Gloucestershire", 51.8F, -2.2F, 52}, {"Greater London", 51.5F, -0.12F, 32}, {"Greater Manchester", 53.5F, -2.3F, 32},
    {"Hampshire", 51.05F, -1.3F, 55}, {"Herefordshire", 52.1F, -2.75F, 38}, {"Hertfordshire", 51.8F, -0.25F, 40},
    {"Isle of Wight", 50.68F, -1.3F, 22}, {"Kent", 51.2F, 0.7F, 62}, {"Lancashire", 53.85F, -2.6F, 55},
    {"Leicestershire", 52.65F, -1.15F, 40}, {"Lincolnshire", 53.1F, -0.25F, 75}, {"Merseyside", 53.45F, -2.95F, 32},
    {"Norfolk", 52.65F, 1.0F, 65}, {"Northamptonshire", 52.3F, -0.85F, 48}, {"Northumberland", 55.25F, -2.0F, 65},
    {"Nottinghamshire", 53.15F, -1.0F, 45}, {"Oxfordshire", 51.8F, -1.3F, 48}, {"Rutland", 52.65F, -0.65F, 18},
    {"Shropshire", 52.6F, -2.75F, 50}, {"Somerset", 51.15F, -2.95F, 60}, {"Staffordshire", 52.85F, -2.0F, 48},
    {"Suffolk", 52.2F, 1.0F, 60}, {"Surrey", 51.25F, -0.4F, 40}, {"Tyne and Wear", 54.97F, -1.55F, 25},
    {"Warwickshire", 52.3F, -1.55F, 45}, {"West Midlands", 52.48F, -1.9F, 32}, {"Wiltshire", 51.35F, -1.95F, 48},
    // Post towns and parts that the file has by another name or not at all.
    {"Kingston upon Hull", 53.745F, -0.335F, 10}, {"Deeside", 53.21F, -3.05F, 12}, {"Teesside", 54.57F, -1.25F, 18},
    {"Tyneside", 54.98F, -1.55F, 20}, {"Wearside", 54.9F, -1.4F, 12}, {"Thanet", 51.36F, 1.38F, 14},
    {"Wirral", 53.35F, -3.07F, 14}, {"Worcestershire", 52.2F, -2.2F, 40}, {"North Yorkshire", 54.1F, -1.5F, 90},
    {"South Yorkshire", 53.5F, -1.3F, 38}, {"West Yorkshire", 53.75F, -1.7F, 38}, {"East Yorkshire", 53.85F, -0.5F, 52},
    {"East Riding", 53.85F, -0.5F, 52}, {"Yorkshire", 53.95F, -1.3F, 100}, {"Isle of Man", 54.23F, -4.55F, 30},
    // Wales
    {"Anglesey", 53.27F, -4.4F, 28}, {"Isle of Anglesey", 53.27F, -4.4F, 28}, {"Carmarthenshire", 51.9F, -4.2F, 45},
    {"Ceredigion", 52.25F, -4.2F, 48}, {"Clwyd", 53.1F, -3.3F, 45}, {"Conwy", 53.15F, -3.75F, 28},
    {"Denbighshire", 53.1F, -3.35F, 32}, {"Dyfed", 52.0F, -4.4F, 75}, {"Flintshire", 53.2F, -3.15F, 25},
    {"Gwent", 51.75F, -3.0F, 32}, {"Gwynedd", 52.85F, -4.0F, 55}, {"Mid Glamorgan", 51.65F, -3.45F, 28},
    {"South Glamorgan", 51.47F, -3.35F, 22}, {"West Glamorgan", 51.68F, -3.9F, 28}, {"Vale of Glamorgan", 51.45F, -3.4F, 20},
    {"Glamorgan", 51.6F, -3.5F, 55}, {"Monmouthshire", 51.78F, -2.87F, 28}, {"Pembrokeshire", 51.85F, -4.9F, 38},
    {"Powys", 52.35F, -3.4F, 72}, {"Wales", 52.35F, -3.8F, 125},
    // Scotland
    {"Aberdeenshire", 57.25F, -2.7F, 70}, {"Angus", 56.75F, -2.9F, 38}, {"Argyll", 56.1F, -5.4F, 85},
    {"Argyll and Bute", 56.1F, -5.4F, 85}, {"Ayrshire", 55.45F, -4.6F, 50}, {"Berwickshire", 55.8F, -2.4F, 32},
    {"Clackmannanshire", 56.15F, -3.75F, 14}, {"Dumfries and Galloway", 55.05F, -4.0F, 80}, {"Dumfriesshire", 55.15F, -3.5F, 45},
    {"East Lothian", 55.95F, -2.75F, 25}, {"Fife", 56.23F, -3.15F, 40}, {"Highland", 57.5F, -4.8F, 145},
    {"Highlands", 57.5F, -4.8F, 145}, {"Isle of Arran", 55.58F, -5.25F, 18}, {"Isle of Bute", 55.82F, -5.07F, 14},
    {"Isle of Lewis", 58.2F, -6.6F, 45}, {"Isle of Mull", 56.45F, -6.0F, 32}, {"Isle of Skye", 57.35F, -6.25F, 45},
    {"Skye", 57.35F, -6.25F, 45}, {"Kincardineshire", 56.95F, -2.4F, 28}, {"Lanarkshire", 55.7F, -3.85F, 45},
    {"Midlothian", 55.83F, -3.1F, 22}, {"Moray", 57.45F, -3.3F, 45}, {"Orkney", 59.0F, -3.0F, 45},
    {"Perthshire", 56.55F, -3.8F, 60}, {"Renfrewshire", 55.85F, -4.55F, 22}, {"Scottish Borders", 55.55F, -2.8F, 60},
    {"Shetland", 60.35F, -1.25F, 65}, {"Stirlingshire", 56.15F, -4.2F, 45}, {"Sutherland", 58.25F, -4.5F, 62},
    {"West Lothian", 55.9F, -3.55F, 20}, {"Scotland", 57.0F, -4.0F, 320},
    // Northern Ireland
    {"County Antrim", 54.85F, -6.2F, 48}, {"County Armagh", 54.3F, -6.6F, 32}, {"County Down", 54.4F, -5.9F, 48},
    {"County Fermanagh", 54.35F, -7.65F, 38}, {"County Londonderry", 54.95F, -6.9F, 40}, {"County Tyrone", 54.6F, -7.2F, 52},
    {"Northern Ireland", 54.65F, -6.8F, 100},
    // The rest is no smaller than the whole file.
    {"England", 52.8F, -1.6F, 420}, {"UK", 55.0F, -3.5F, 700}, {"United Kingdom", 55.0F, -3.5F, 700},
};

}  // namespace dm::search
