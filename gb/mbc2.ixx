module;

export module gb:mapper.mbc2;
import :mapper;
import class_registry;

namespace gb
{

class c_mbc2 : public c_gbmapper
{
  public:
    static inline register_class<mapper_registry, c_mbc2> registration;
    static std::vector<c_gbmapper::s_mapper_info> get_registry_info()
    {
        return {
            {
                .number = 5,
                .name = "MBC2",
                .constructor = []() { return std::make_unique<c_mbc2>(); },
            },
            {
                .number = 6,
                .name = "MBC2 + BATTERY",
                .pak_features = PAK_FEATURES::BATTERY,
                .constructor = []() { return std::make_unique<c_mbc2>(); },
            },
        };
    }

    c_mbc2() = default;

    void write_byte(uint16_t address, uint8_t data)
    {
        switch (address >> 12) {
            case 0:
            case 1: //0000-1FFF ram enable
                if (address & 0x0100) //least significant bit of upper address byte must be zero
                    return;
                ram_enable = data;
                break;
            case 2:
            case 3: //2000-3FFF rom bank
                if (!(address & 0x0100)) //least significant bit of upper address byte must be one
                    return;
                bank = data & 0x1F;
                if (bank == 0)
                    bank = 1;
                break;
            case 0xA:
                if (address < 0xA200) {
                    if (ram && (ram_enable & 0xF) == 0xA)
                        *(ram.get() + (address & 0x1FF)) = data & 0xF;
                }
                break;
            default:
                int x = 1;
                break;
        }
    }

    uint8_t read_byte(uint16_t address)
    {
        int a;
        switch (address >> 12) {
            case 0: //0000-3FFF rom 0
            case 1:
            case 2:
            case 3:
                return c_gbmapper::read_byte(address);
                break;
            case 4: //4000-7FFF rom bank
            case 5:
            case 6:
            case 7:
                a = (address & 0x3FFF);
                a += bank * 0x4000;
                return *(rom + a);
                break;
            case 0xA: //A000-BFFF ram
                if (address < 0xA200) {
                    if (ram && (ram_enable & 0xF) == 0xA)
                        return ram[address & 0x1FF] & 0xF;
                }
                return 0;
                break;
        }
        return 0;
    }

    void reset()
    {
        bank = 0;
        ram_enable = 0;
        mode = 0;
        ram_bank = 0;
        rom_banks = (32 << *(rom + 0x148)) / 16;
        c_gbmapper::reset();
    }

  private:
    int bank;
    int ram_bank;
    int ram_enable;
    int mode;
    int rom_banks;
};

} //namespace gb