#include "movie_loader.hpp"

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <cctype>
#include <utility>
#include <stdexcept>

using namespace std;

// 따옴표 CSV 한 줄 파싱
static vector<string> parseQuotedCSVLine(const string& line)
{
    vector<string> tokens;
    string current;
    bool in_quotes = false;

    for (size_t i = 0; i < line.size(); ++i)
    {
        char c = line[i];

        if (c == '"')                       // 따옴표 토글
        {
            // "" 이스케이프 처리
            if (in_quotes && i + 1 < line.size() && line[i + 1] == '"')
            {
                current += '"';
                ++i;                       // 다음 따옴표 스킵
            }
            else
            {
                in_quotes = !in_quotes;
            }
        }
        else if (c == ',' && !in_quotes)    // 필드 경계
        {
            tokens.push_back(current);
            current.clear();
        }
        else
        {
            current += c;
        }
    }
    tokens.push_back(current);              // 마지막 토큰
    return tokens;
}

// 앞뒤 큰따옴표 제거
static string stripQuotes(const string& s)
{
    size_t start = 0, end = s.size();
    while (start < end && s[start] == '"') ++start;
    while (end > start && s[end - 1] == '"') --end;
    return s.substr(start, end - start);
}

// CSV → Movie 벡터 로드
vector<Movie> load_movies_with_dense_vector(const string& filename)
{
    vector<Movie> movies;
    ifstream file(filename);
    if (!file.is_open())
    {
        cerr << "파일 열기 실패: " << filename << '\n';
        return movies;
    }

    string header;
    getline(file, header);  // 첫 줄(헤더) 스킵

    string line;
    while (getline(file, line))
    {
        // 따옴표 처리 포함 파싱
        vector<string> tk = parseQuotedCSVLine(line);

        // 최소 6열(원본) + 임베딩 벡터 확인
        if (tk.size() < 6)
        {
            cerr << "[경고] 열 부족, 행 스킵: " << line << '\n';
            continue;
        }

        // 모든 셀 공통으로 앞뒤 따옴표 제거
        for (string& t : tk) t = stripQuotes(t);

        Movie m;
        m.title = tk[0];
        m.original_language = tk[1];
        m.overview = tk[2];
        m.release_date = tk[3];

        try
        {
            m.popularity = stod(tk[4]);
            m.vote_average = stod(tk[5]);
        }
        catch (const invalid_argument&)
        {
            cerr << "[경고] 숫자 변환 실패, 행 스킵: " << m.title << '\n';
            continue;
        }

        // 임베딩 벡터 파싱
        for (size_t i = 6; i < tk.size(); ++i)
        {
            try
            {
                m.v_dense.push_back(stod(tk[i]));
            }
            catch (...)
            {
                m.v_dense.push_back(0.0);      // 실패 시 0.0
            }
        }

        movies.emplace_back(std::move(m));
    }
    return movies;
}

// 사용자 평점 입력
void update_user_rating(vector<Movie>& movies)
{
    std::cout << "\n[🎬 시청한 영화 평점 입력]\n";
    while (true)
    {
        string title;
        cout << "평가할 영화 제목 입력 (종료:q): ";
        getline(cin, title);
        if (title == "q") break;

        bool found = false;
        for (Movie& m : movies)
        {
            if (m.title == title)
            {
                double r;
                cout << "평점(0~10): ";
                cin >> r;
                cin.ignore(numeric_limits<streamsize>::max(), '\n');

                if (r < 0 || r > 10)
                {
                    cout << "  범위 오류! 0~10 사이 입력\n";
                    break;
                }
                m.user_rating = r;
                cout << "  ✔ 입력 완료\n";
                found = true;
                break;
            }
        }
        if (!found) cout << "제목을 찾을 수 없습니다.\n";
    }
}

// 사용자 평점 영화 출력
void print_rated_movies(const vector<Movie>& movies)
{
    cout << "\n===== 사용자가 평가한 영화 =====\n";
    for (const Movie& m : movies)
    {
        if (m.user_rating > 0.0)
        {
            cout << "- " << m.title
                << " (평점 " << m.user_rating << ")\n";
        }
    }
}
