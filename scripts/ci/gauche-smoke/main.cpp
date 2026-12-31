#include <gauche/gauche.hpp>

int main()
{
    const auto index = gauche::Index::create();
    return index && index->classify_point({51.5, -0.1}).ok() ? 0 : 1;
}
