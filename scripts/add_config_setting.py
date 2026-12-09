"""Add one compiled native setting to the Smart! Mod Settings Blueprint in Unreal Editor."""
import argparse

import unreal


CONFIG = "/SmartFoundations/SmartFoundations/Config/Smart_Config.Smart_Config"


def add_setting(section_name, key, like):
    asset = unreal.load_object(None, CONFIG)
    native = unreal.get_default_object(unreal.SmartFoundationsModConfiguration)
    authored = unreal.get_default_object(asset.generated_class())
    sections = authored.root_section.section_properties
    section = sections.get(section_name)
    native_section = native.root_section.section_properties.get(section_name)
    if not section or not native_section:
        raise ValueError(f"Section {section_name} must exist in both the native and authored settings.")
    source = native_section.section_properties.get(key)
    if not source:
        raise ValueError(f"Rebuild the Editor module with {section_name}.{key} before adding its menu entry.")

    value_types = (unreal.ConfigPropertyBool, unreal.ConfigPropertyInteger, unreal.ConfigPropertyFloat)
    value_type = next((kind for kind in value_types if type(source) is kind), None)
    if value_type is None:
        raise ValueError(f"Choose an editor widget explicitly for {source.get_class().get_name()}")
    template_section, _, template_key = like.partition(".")
    template_group = sections.get(template_section)
    template = template_group.section_properties.get(template_key) if template_group else None
    if not isinstance(template, value_type) or template.get_class() == source.get_class():
        raise ValueError(f"{like} must be an authored {value_type.__name__} menu entry.")
    widget_class = template.get_class()
    widget_name = "BP_" + source.get_class().get_name()
    if widget_class.get_path_name() != f"/SML/Interface/UI/Menu/Mods/ConfigProperties/{widget_name}.{widget_name}_C":
        raise ValueError(f"{like} uses a custom widget. Author its extra settings in the Editor.")
    # The same SML numeric class can render a slider, spin box or enum with different bounds.
    widget_fields = ()
    if value_type in (unreal.ConfigPropertyInteger, unreal.ConfigPropertyFloat):
        widget_fields = ("widget_type", "min_value", "max_value")
        if value_type is unreal.ConfigPropertyInteger:
            widget_fields += ("enum_class",)
        if not template.get_editor_property("min_value") <= source.default_value <= template.get_editor_property("max_value"):
            raise ValueError(f"The new default does not fit {like}'s bounds. Choose another template or author it in the Editor.")
    native_fields = ("display_name", "tooltip", "default_value", "requires_world_reload", "hidden", "allow_user_reset")
    properties = {name: source.get_editor_property(name) for name in native_fields}
    properties.update({name: template.get_editor_property(name) for name in widget_fields})
    leaves = section.section_properties
    if key in leaves:
        current = leaves[key]
        if (current and current.get_class() == widget_class
                and all(current.get_editor_property(name) == value for name, value in properties.items())):
            unreal.log(f"{section_name}.{key} already matches the compiled setting and selected widget.")
            return
        raise ValueError(f"{section_name}.{key} already exists with different settings. Review it in the Editor.")

    if asset.get_outermost() in unreal.EditorLoadingAndSavingUtils.get_dirty_content_packages():
        raise RuntimeError("Save or discard the existing Smart_Config edits before adding a setting.")
    with unreal.ScopedEditorTransaction(f"Add Smart! setting {section_name}.{key}"):
        asset.modify()
        section.modify()
        leaf = unreal.new_object(widget_class, outer=section)
        leaf.set_editor_properties(properties)
        leaf.set_editor_property("value", source.default_value)
        leaves[key] = leaf
        section.set_editor_property("section_properties", leaves)
        try:
            if not unreal.EditorAssetLibrary.save_loaded_asset(asset, False):
                raise RuntimeError("Could not save Smart_Config.")
        except Exception:
            del leaves[key]
            section.set_editor_property("section_properties", leaves)
            raise
    unreal.log(f"Added {section_name}.{key} using {widget_class.get_name()}.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("section")
    parser.add_argument("key")
    parser.add_argument("--like", required=True, help="existing Section.Key with the same widget, bounds and enum")
    args = parser.parse_args()
    add_setting(args.section, args.key, args.like)
