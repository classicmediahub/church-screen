#pragma once
#include <cctype>
#include <map>
#include <regex>
#include <sstream>
#include <string>

inline std::string to_digits(const std::string &in)
{
	static const std::map<std::string, int> num = {{"one",1},{"two",2},{"three",3},{"four",4},{"five",5},{"six",6},{"seven",7},
		{"eight",8},{"nine",9},{"ten",10},{"eleven",11},{"twelve",12},{"thirteen",13},{"fourteen",14},{"fifteen",15},
		{"sixteen",16},{"seventeen",17},{"eighteen",18},{"nineteen",19},{"twenty",20},{"thirty",30},{"forty",40},
		{"fifty",50},{"sixty",60},{"seventy",70},{"eighty",80},{"ninety",90}};
	std::string clean, word, out;
	for (unsigned char c : in) clean += std::isalnum(c) ? (char)std::tolower(c) : ' ';
	std::istringstream words(clean);
	int n = -1;
	auto flush = [&] { if (n >= 0) out += std::to_string(n) + " "; n = -1; };
	while (words >> word) {
		if (word == "first") word = "1"; else if (word == "second") word = "2"; else if (word == "third") word = "3";
		else if (word == "psalm") word = "psalms";
		auto it = num.find(word);
		if (word == "hundred" && n > 0 && n < 10) n *= 100;
		else if (word == "and" && n >= 100) continue;
		else if (it != num.end()) {
			int v = it->second;
			bool joins = (n >= 100 && n % 100 == 0) || (n >= 20 && n < 100 && n % 10 == 0 && v < 10);
			if (joins) n += v; else { flush(); n = v; }
		} else { flush(); out += word + " "; }
	}
	flush();
	return out;
}

// Returns the last reference spoken, such as "John 3:16", or an empty string
inline std::string find_reference(const std::string &speech)
{
	static const char *books[] = {"Genesis","Exodus","Leviticus","Numbers","Deuteronomy","Joshua","Judges","Ruth","1 Samuel","2 Samuel","1 Kings","2 Kings","1 Chronicles","2 Chronicles","Ezra","Nehemiah","Esther","Job","Psalms","Proverbs","Ecclesiastes","Song of Solomon","Isaiah","Jeremiah","Lamentations","Ezekiel","Daniel","Hosea","Joel","Amos","Obadiah","Jonah","Micah","Nahum","Habakkuk","Zephaniah","Haggai","Zechariah","Malachi","Matthew","Mark","Luke","John","Acts","Romans","1 Corinthians","2 Corinthians","Galatians","Ephesians","Philippians","Colossians","1 Thessalonians","2 Thessalonians","1 Timothy","2 Timothy","Titus","Philemon","Hebrews","James","1 Peter","2 Peter","1 John","2 John","3 John","Jude","Revelation"};
	const std::string text = " " + to_digits(speech);
	std::string best;
	long best_end = -1, best_start = 0;
	for (const char *book : books) {
		std::string low = book;
		for (char &c : low) c = (char)std::tolower((unsigned char)c);
		std::regex re(" " + low + " (?:chapter )?(\\d+) (?:(?:and )?verses? )?(\\d+)(?= )");
		for (std::sregex_iterator m(text.begin(), text.end(), re), end; m != end; ++m) {
			long start = m->position(), stop = start + m->length();
			if (stop > best_end || (stop == best_end && start < best_start)) {
				best = std::string(book) + " " + (*m)[1].str() + ":" + (*m)[2].str();
				best_end = stop; best_start = start;
			}
		}
	}
	return best;
}
