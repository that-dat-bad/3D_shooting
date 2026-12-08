#include <chrono>
#include <iostream>
#include <thread>
#include "nested/helper.h"

int main() {
    std::cout << "SampleApp started. version=" << GetSampleVersion() << std::endl;
    std::this_thread::sleep_for(std::chrono::seconds(10));
    return 0;
}
