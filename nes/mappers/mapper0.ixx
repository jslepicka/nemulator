export module nes:mapper.mapper0;
import :mapper;
import class_registry;
import nemulator.std;

namespace nes
{

class c_mapper0 : public c_mapper
{
  public:
    static inline register_class<nes_mapper_registry, c_mapper0> registration;
    static std::vector<c_mapper::s_mapper_info> get_registry_info()
    {
        return {
            {
                .number = 0,
                .name = "NROM",
                .constructor = []() { return std::make_unique<c_mapper0>(); },
            },
        };
    }
};

} //namespace nes