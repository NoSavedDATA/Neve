#pragma once

#include <algorithm>
#include <map>
#include <string>
#include <optional>
#include <vector>






bool ends_with(std::string str_input, std::string str_end);

bool begins_with(const std::string& str_input, const std::string& str_start);

bool contains_str(const std::string& str_input, const std::string& str_sub);


std::string remove_suffix(const std::string& input_string, std::string suffix);

std::string remove_substring(const std::string& str, const std::string& substr);

bool starts_with(const char* str, const char* sub);


std::string erase_before_pattern(std::string s, std::string pattern);

char *str_to_char(std::string str);





int count_pattern(const std::string& text, const std::string& pattern);

std::vector<std::string> split_str(const std::string& str, char delimiter);

std::vector<std::string> split(const char* input, const std::string& delimiter);


bool in_char(char ch, const std::vector<char>& list);

bool in_str(std::string str, std::vector<std::string> list);

bool in_int(int value, const std::vector<int> list);

bool in_int_ptr(int value, int *list, int size);

bool in_float_vec(float value, const std::vector<float>& list);

bool in_char_ptr_vec(const char *value, const std::vector<char *>& list);

bool in_floatptr_vec(const float *value, const std::vector<float *>& list);

bool in_int8ptr_vec(const int8_t* value, const std::vector<int8_t*>& list);

std::vector<std::string> concat_str_vec(std::vector<std::string> l, std::vector<std::string> r);

std::vector<int> concat_int_vec(std::vector<int> l, std::vector<int>r);

extern bool ShallCodegen;

bool in_vec(int value, const std::vector<char>& list);

template<typename T>
bool in_vec(const T& str, const std::vector<T>& list) {
    return std::find(list.begin(), list.end(), str) != list.end();
}
template<typename T, typename U>
bool in_vec(const T& str, const std::vector<std::tuple<T, U>>& list) {
    return std::find_if(list.begin(), list.end(), [&str](const std::tuple<T, U>& item) {
        return std::get<0>(item) == str;
    }) != list.end();
}
template<typename T, typename U, typename W>
bool in_vec(const T& str, const std::vector<std::tuple<T,U,W>>& list) {
    return std::find_if(list.begin(), list.end(), [&str](const std::tuple<T,U,W>& item) {
        return std::get<0>(item) == str;
    }) != list.end();
}


template<typename T>
bool in_matrix(const T& str, const std::vector<std::vector<T>>& list) {
    for(auto &row : list)
        if(std::find(row.begin(), row.end(), str) != row.end())
            return true;
    return false;
}



template<typename T, typename U>
bool map_has_val(std::map<T, U>& map, U x) {
    for(auto &[key, val] : map)
        if (val==x)
            return true;
    return false;
}
template<typename T, typename U>
bool map_has_val(std::unordered_map<T, U>& map, U x) {
    for(auto &[key, val] : map)
        if (val==x)
            return true;
    return false;
}


template<typename T, typename U>
std::optional<T> get_key_for_val(std::map<T, U>& map, U& x) {
    for (auto& [key, val] : map) {
        if (val == x) {
            return key;
        }
    }
    return std::nullopt; // Return empty optional if no match is found
}
template<typename T, typename U>
std::optional<T> get_key_for_val(std::unordered_map<T, U>& map, U& x) {
    for (auto& [key, val] : map) {
        if (val == x) {
            return key;
        }
    }
    return std::nullopt; // Return empty optional if no match is found
}


template<typename T>
bool in_composite(T query,
            std::unordered_map<T, std::vector<std::vector<T>>>& composite) {

    for (const auto& [inner_key, vec_of_vecs] : composite) {
        if (vec_of_vecs.size()==0)
            continue;
        
        if (inner_key == query)
            return true;
        
        for (const auto& inner_vec : vec_of_vecs) {
            if (std::find(inner_vec.begin(), inner_vec.end(), query) != inner_vec.end()) {
                return true;
            }
        }
    }
    
    return false;
}



bool is_number(std::string s); 

bool is_int(const std::string& str); 

bool is_float(const std::string& str);


int round_nearest_pow2(int x); 

bool CheckIsEquivalent(std::string LType, std::string RType);
