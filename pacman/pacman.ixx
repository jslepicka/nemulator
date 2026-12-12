module;

export module pacman;
import nemulator.std;

import :vid;
import :psg;
import system;
import class_registry;
import nemulator.buttons;
import z80;
import crc32;

namespace pacman
{

export struct s_roms
{
    std::string filename;
    uint32_t crc32;
    uint32_t length;
    uint32_t offset;
    uint8_t *loc;
};

export enum class PACMAN_MODEL
{
    PACMAN,
    MSPACMAN,
    MSPACMNF,
    MSPACMAB
};

export class c_pacman : public c_system
{
  public:
    static inline register_class<system_registry, c_pacman> registration;
    static std::vector<s_system_info> get_registry_info()
    {
        return {
            {
                .is_arcade = 1,
                .name = "Arcade",
                .identifier = "pacman",
                .title = "Pac-Man",
                .display_info = get_display_info(),
                .button_map = get_button_map(),
                .input_info = get_input_info(),
                .volume = pow(10.0f, -3.0f / 20.0f), //reduce by 3dB
                .constructor = []() { return std::make_unique<c_pacman>(); },
            },
            {
                .is_arcade = 1,
                .name = "Arcade",
                .identifier = "mspacmab",
                .title = "Ms. Pac-Man (Bootleg)",
                .display_info = get_display_info(),
                .button_map = get_button_map(),
                .input_info = get_input_info(),
                .volume = pow(10.0f, -3.0f / 20.0f), //reduce by 3dB
                .constructor = []() { return std::make_unique<c_pacman>(PACMAN_MODEL::MSPACMAB); },
            },
        };
    }

    c_pacman(PACMAN_MODEL model = PACMAN_MODEL::PACMAN)
    {
        prg_rom = std::make_unique<uint8_t[]>(64 * 1024);
        work_ram = std::make_unique<uint8_t[]>(1 * 1024);

        z80 = std::make_unique<c_z80<c_pacman>>(*this, &nmi, &irq, &data_bus);
        pacman_vid = std::make_unique<c_pacman_vid>([this](int irq) { this->set_irq(irq); });
        pacman_psg = std::make_unique<c_pacman_psg>();
        loaded = 0;
        this->model = model;

        reset();
    }

    virtual ~c_pacman() = default;

    virtual int load()
    {
        // clang-format off
        std::vector<s_roms> pacman_roms = {
            {"pacman.6e", 0xc1e6ab10, 4096,      0, prg_rom.get()},
            {"pacman.6f", 0x1a6fb2d4, 4096, 0x1000, prg_rom.get()},
            {"pacman.6h", 0xbcdd1beb, 4096, 0x2000, prg_rom.get()},
            {"pacman.6j", 0x817d94e3, 4096, 0x3000, prg_rom.get()},
            {"pacman.5e", 0x0c944964, 4096,      0, pacman_vid->tile_rom.get()},
            {"pacman.5f", 0x958fedf9, 4096,      0, pacman_vid->sprite_rom.get()},
            {"82s123.7f", 0x2fc650bd,   32,      0, pacman_vid->color_rom.get()},
            {"82s126.4a", 0x3eb3a8e4,  256,      0, pacman_vid->pal_rom.get()},
            {"82s126.1m", 0xa9cc86bf,  256,      0, pacman_psg->sound_rom.get()},
            {"82s126.3m", 0x77245b66,  256,  0x100, pacman_psg->sound_rom.get()},
        };

        std::vector<s_roms> mspacmab_roms = {
            {    "boot1", 0xd16b31b7, 4096,      0, prg_rom.get()},
            {    "boot2", 0x0d32de5e, 4096, 0x1000, prg_rom.get()},
            {    "boot3", 0x1821ee0b, 4096, 0x2000, prg_rom.get()},
            {    "boot4", 0x165a9dd8, 4096, 0x3000, prg_rom.get()},
            {    "boot5", 0x8c3e6de6, 4096, 0x8000, prg_rom.get()},
            {    "boot6", 0x368cb165, 4096, 0x9000, prg_rom.get()},
            {       "5e", 0x5c281d01, 4096,      0, pacman_vid->tile_rom.get()},
            {       "5f", 0x615af909, 4096,      0, pacman_vid->sprite_rom.get()},
            {"82s123.7f", 0x2fc650bd,   32,      0, pacman_vid->color_rom.get()},
            {"82s126.4a", 0x3eb3a8e4,  256,      0, pacman_vid->pal_rom.get()},
            {"82s126.1m", 0xa9cc86bf,  256,      0, pacman_psg->sound_rom.get()},
            {"82s126.3m", 0x77245b66,  256,  0x100, pacman_psg->sound_rom.get()},
        };
        // clang-format on

        std::vector<s_roms> romset;

        switch (model) {
            case PACMAN_MODEL::PACMAN:
                romset = pacman_roms;
                prg_mask = 0x7FFF;
                break;
            case PACMAN_MODEL::MSPACMAB:
                romset = mspacmab_roms;
                prg_mask = 0xFFFF;
                break;
            default:
                return 0;
        }

        if (!load_romset(romset))
            return 0;

        loaded = 1;
        //this needs to be done after color roms are loaded
        pacman_vid->build_color_lookup();
        return 0;
    }

    int is_loaded()
    {
        return loaded;
    }

    int emulate_frame()
    {
        pacman_psg->clear_buffer();
        for (int line = 0; line < 264; line++) {
            pacman_vid->execute(384);
            z80->execute(192);
            pacman_psg->execute(6);
        }
        frame_counter++;
        return 0;
    }

    virtual int reset()
    {
        irq = 0;
        nmi = 0;
        data_bus = 0;
        z80->reset();
        pacman_vid->reset();
        frame_counter = 0;
        irq_enabled = 0;
        IN0 = 0x9F;
        IN1 = 0xFF;
        return 0;
    }

    int get_sound_buf(const float **buf)
    {
        return pacman_psg->get_buffer(buf);
    }

    void set_audio_freq(double freq)
    {
        pacman_psg->set_audio_rate(freq);
    }

    void set_input(int input)
    {
        IN0 = (~input) & 0x2F | 0x10 | //rack advance
              0x80;  //credit button
        IN1 = 0xFF;

        if (input & 0x80) {
            IN1 &= ~0x20;
        }
    }

    int *get_video()
    {
        return (int *)pacman_vid->fb.get();
    }

    
    void set_irq(int irq)
    {
        irq_input = irq;
        if (irq_input && irq_enabled) {
            this->irq = 1;
        }
        else {
            this->irq = 0;
        }
    }

    void enable_mixer()
    {
        pacman_psg->enable_mixer();
    }

    void disable_mixer()
    {
        pacman_psg->disable_mixer();
    }

    static const std::vector<s_button_map> &get_button_map()
    {
        // clang-format off
        static const std::vector<s_button_map> button_map = {
            {BUTTON_1UP,     0x01, "Up"},
            {BUTTON_1LEFT,   0x02, "Left"},
            {BUTTON_1RIGHT,  0x04, "Right"},
            {BUTTON_1DOWN,   0x08, "Down"},
            {BUTTON_1SELECT, 0x20, "Coin"},
            {BUTTON_1START,  0x80, "Start"},
        };
        // clang-format on
        return button_map;
    }

    static const s_system_info::s_display_info &get_display_info()
    {
        static const s_system_info::s_display_info display_info = {
            .fb_width = 288,
            .fb_height = 224,
            .rotation = 90,
            .aspect_ratio = 3.0 / 4.0,
        };
        return display_info;
    }

    //all Pac-Man variants share one input configuration
    static const s_system_info::s_input_info &get_input_info()
    {
        static const s_system_info::s_input_info input_info = {
            .identifier = "pacman",
            .name = "Pac-Man",
        };
        return input_info;
    }

    uint8_t z80_read_byte(uint16_t address)
    {
        return read_byte(address);
    }

    void z80_write_byte(uint16_t address, uint8_t data)
    {
        write_byte(address, data);
    }
    uint8_t z80_read_port(uint8_t port)
    {
        return read_port(port);
    }

    void z80_write_port(uint8_t port, uint8_t data)
    {
        write_port(port, data);
    }

    void z80_int_ack()
    {
    }

  protected:
    /*
     * 0000 0000 0000 0000  0000 prg start
     * 0011 1111 1111 1111  3FFF prg end
     * 0100 0000 0000 0000  4000 vid ram start
     * 0100 0011 1111 1111  43FF vid ram end
     * 0100 0100 0000 0000  4400 color ram start
     * 0100 0111 1111 1111  47FF color ram end
     * 0100 1000 0000 0000  4800 empty start
     * 0100 1011 1111 1111  4BFF empty end
     * 0100 1100 0000 0000  4C00 work ram start
     * 0100 1111 1110 1111  4FEF work ram end
     * 0100 1111 1111 0000  4FF0 sprite ram start
     * 0100 1111 1111 1111  4FFF sprite ram end
     * 0101 0000 0000 0000  5000 io
     * 0101 1111 1111 1111  5FFF io end
     * 0110 0000 0000 0000  6000
     * 0111 0000 0000 0000  7000
     */

    /* io range
     * 0101 0000 0000 0000  5000 start
     * 0101 0000 0000 0111  5007 end
     * 0101 0000 0100 0000  5040 start sound
     * 0101 0000 0101 1111  505F sound end
     * 0101 0000 0110 0000  5060 sprite start
     * 0101 0000 0110 1111  506F sprite end
     * 0101 0000 0111 0000  5070 unused start
     * 0101 0000 0111 1111  507F unused end
     * 0101 0000 1000 0000  5080 dip switch
     * 0101 0000 1100 0000  50C0 watchdog
     */
    virtual uint8_t read_byte(uint16_t address)
    {
        address &= prg_mask;
        if (address <= 0x3FFF || address >= 0x8000) {
            return prg_rom[address];
        }
        //not sure if masking here is correct
        //address &= 0x5FFF;
        if (address <= 0x47FF) {
            return pacman_vid->read_byte(address);
        }
        else if (address >= 0x4C00 && address <= 0x4FEF) {
            return work_ram[address - 0x4C00];
        }
        else if (address <= 0x4FFF) {
            return pacman_vid->read_byte(address);
        }
        else {
            if (address == 0x5000) {
                return IN0;
            }
            else if (address == 0x5040) {
                return IN1;
            }
            else if (address == 0x5080) {
                //dip switch
                return 1 << 0 | //coins per game 0=free play, 1=1, 2=1 per 2 games, 3=2
                       3 << 2 | //lives per game 0=1, 1=2, 2=3, 3=5
                       0 << 4 | //bonus for extra life 0=10000, 1=15000, 2=20000, 3=none
                       1 << 6 | //difficulty 0=hard, 1=normal
                       1 << 7;  //ghost names 0=alternate, 1=normal
            }
        }
        return 0;
    }

    virtual void write_byte(uint16_t address, uint8_t data)
    {
        address &= prg_mask;
        if (address <= 0x3FFF || address >= 0x8000) {
            return;
        }
        address &= 0x5FFF;
        if (address <= 0x47FF) {
            pacman_vid->write_byte(address, data);
        }
        else if (address >= 0x4C00 && address <= 0x4FEF) {
            work_ram[address - 0x4C00] = data;
        }
        else if (address <= 0x4FFF) {
            pacman_vid->write_byte(address, data);
        }
        else {
            //io
            address &= 0xFF;
            if (address >= 0x40 && address <= 0x5F) {
                pacman_psg->write_byte(address, data);
            }
            else if (address >= 0x60 && address <= 0x6F) {

                pacman_vid->sprite_locs[address - 0x60] = data;
            }
            else {
                switch (address) {
                    case 0x00:
                        if (data) {
                            irq_enabled = 1;
                            set_irq(irq_input);
                        }
                        else {
                            irq_enabled = 0;
                            set_irq(irq_enabled);
                        }
                        break;
                    case 0x01:
                        //sound
                        pacman_psg->mute(!data);
                        break;
                    case 0x07:
                        //coin counter
                        break;
                    case 0xC0:
                        //watchdog reset
                        break;
                    default:
                        break;
                }
            }
        }
    }

    uint8_t read_port(uint8_t port)
    {
        return 0;
    }

    void write_port(uint8_t port, uint8_t data)
    {
        if (port == 0x00) {
            data_bus = data;
        }
    }

    int load_romset(std::vector<pacman::s_roms> &romset)
    {
        for (auto &r : romset) {
            std::ifstream file;
            std::string fn = (std::string)path + (std::string) "/" + r.filename;
            file.open(fn, std::ios_base::in | std::ios_base::binary);
            if (file.is_open()) {
                file.read((char *)(r.loc + r.offset), r.length);
                file.close();
            }
            else {
                return 0;
            }
            int crc = get_crc32((unsigned char *)(r.loc + r.offset), r.length);
            if (crc != r.crc32) {
                return 0;
            }
            int x = 1;
        }
        return 1;
    }

  protected:
    std::unique_ptr<c_z80<c_pacman>> z80;
    std::unique_ptr<c_pacman_vid> pacman_vid;
    std::unique_ptr<c_pacman_psg> pacman_psg;
    std::unique_ptr<uint8_t[]> prg_rom;
    std::unique_ptr<uint8_t[]> prg_rom_overlay; //for ms. pacman
    std::unique_ptr<uint8_t[]> work_ram;

    int nmi;
    int irq;
    uint8_t data_bus;

    uint8_t IN0;
    uint8_t IN1;
    uint64_t frame_counter;
    int irq_enabled;
    int irq_input;
    int loaded;

    PACMAN_MODEL model;
    int prg_mask;
};



} //namespace pacman