#pragma once
// When to show the "Write a review" block in the source properties (Microsoft Store build only). Pure logic without
// OBS or Windows, tested in core/tests/test_review_prompt.cpp. Everything stays in settings.json on this PC.
namespace trackspin {

struct ReviewState {
	long long first_day = 0; // local days since 1970-01-01; 0 = nothing counted yet
	long long last_day = 0;
	int days = 0;            // different days on which music played
	bool done = false;       // "Write a review" or "Don't show again" was clicked
};

constexpr int kReviewDays = 5;
constexpr long long kReviewMinAge = 7; // days since the first counted one

// Music plays today. Returns true when the state changed and must be saved.
inline bool review_count_day(ReviewState &s, long long today)
{
	if (s.done || today <= 0 || today == s.last_day)
		return false;
	// Nothing counted, a damaged file, or the clock was set back: start over rather than ask too early.
	if (s.days <= 0 || s.first_day <= 0 || s.last_day < s.first_day || today < s.last_day) {
		s.first_day = s.last_day = today;
		s.days = 1;
		return true;
	}
	s.last_day = today;
	if (s.days < kReviewDays)
		++s.days;
	return true;
}

inline bool review_due(const ReviewState &s, long long today)
{
	return !s.done && s.days >= kReviewDays && s.first_day > 0 && s.last_day >= s.first_day && today >= s.last_day &&
	       today - s.first_day >= kReviewMinAge;
}

} // namespace trackspin
