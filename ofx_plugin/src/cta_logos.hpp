#pragma once

namespace simple_cta {
constexpr int kSocialLogoSize = 128;
// Indices: 0=YouTube, 1=X, 2=BuyMeACoffee, 3=Discord, 4=Patreon,
//          5=Instagram, 6=TikTok, 7=Twitch, 8=GitHub, 9=Mastodon, 10=Bluesky, 11=Ko-fi
const unsigned char* getSocialLogoAlpha128(int index);
const unsigned char* getThumbUpOutlineAlpha128();
const unsigned char* getThumbUpFilledAlpha128();
} // namespace simple_cta
