#include "utility/uuid.h"

#include <iomanip>
#include <random>
#include <sstream>

namespace rpos {

std::string make_uuid() {
  std::random_device rd;
  std::mt19937 gen(rd());
  std::uniform_int_distribution<int> dist(0, 255);
  unsigned char bytes[16];
  for (unsigned char& byte : bytes) {
    byte = static_cast<unsigned char>(dist(gen));
  }
  bytes[6] = static_cast<unsigned char>((bytes[6] & 0x0f) | 0x40);
  bytes[8] = static_cast<unsigned char>((bytes[8] & 0x3f) | 0x80);

  std::ostringstream os;
  os << std::hex << std::nouppercase << std::setfill('0');
  auto write = [&](int index) { os << std::setw(2) << static_cast<int>(bytes[index]); };
  write(0);
  write(1);
  write(2);
  write(3);
  os << '-';
  write(4);
  write(5);
  os << '-';
  write(6);
  write(7);
  os << '-';
  write(8);
  write(9);
  os << '-';
  write(10);
  write(11);
  write(12);
  write(13);
  write(14);
  write(15);
  return os.str();
}

}  // namespace rpos
