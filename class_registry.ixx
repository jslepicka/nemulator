export module class_registry;

export template <typename T> class c_class_registry
{
  public:
    static T &get_registry()
    {
        static T registry;
        return registry;
    }
};

//Each registered class declares one of these as a static inline member, e.g.,
//    static inline register_class<system_registry, c_nes> registration;
//It must be a member of a non-template class.  A static member of a class template (e.g., one inherited
//from a base class template) is only initialized if something references it ([temp.inst]/4), and
//MSVC enforces this since VS 18.7.
export template <typename registry, typename class_name> struct register_class
{
    register_class()
    {
        registry::_register(class_name::get_registry_info());
    }
};