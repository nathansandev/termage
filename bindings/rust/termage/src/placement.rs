//! Image placement geometry.

use termage_sys as sys;

/// Where and how to draw an image in the terminal grid.
///
/// Defaults match the C ABI null-placement defaults: natural size, aspect
/// preserved, centered.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Placement {
    /// Target width in cells (`0` = natural).
    pub cols: u32,
    /// Target height in cells (`0` = natural).
    pub rows: u32,
    /// Preserve aspect ratio (default `true`).
    pub preserve_aspect: bool,
    /// Horizontal align: `-1` left, `0` center, `1` right.
    pub halign: i32,
    /// Vertical align: `-1` top, `0` middle, `1` bottom.
    pub valign: i32,
    /// Kitty graphics protocol z-index (`0` = text layer).
    pub z_index: i32,
    /// Kitty graphics protocol precise X offset in pixels.
    pub offset_x_px: u32,
    /// Kitty graphics protocol precise Y offset in pixels.
    pub offset_y_px: u32,
}

impl Default for Placement {
    fn default() -> Self {
        Self {
            cols: 0,
            rows: 0,
            preserve_aspect: true,
            halign: 0,
            valign: 0,
            z_index: 0,
            offset_x_px: 0,
            offset_y_px: 0,
        }
    }
}

impl Placement {
    /// Start a builder (same defaults as [`Placement::default`]).
    ///
    /// # Examples
    ///
    /// ```
    /// use termage::Placement;
    ///
    /// let p = Placement::builder().cols(40).preserve_aspect(true).build();
    /// assert_eq!(p.cols, 40);
    /// assert!(p.preserve_aspect);
    /// ```
    pub fn builder() -> PlacementBuilder {
        PlacementBuilder {
            placement: Placement::default(),
        }
    }

    pub(crate) fn to_raw(self) -> sys::termage_placement {
        sys::termage_placement {
            cols: self.cols,
            rows: self.rows,
            preserve_aspect: if self.preserve_aspect { 1 } else { 0 },
            halign: self.halign,
            valign: self.valign,
            z_index: self.z_index,
            offset_x_px: self.offset_x_px,
            offset_y_px: self.offset_y_px,
        }
    }
}

/// Builder for [`Placement`].
#[derive(Debug, Clone)]
pub struct PlacementBuilder {
    placement: Placement,
}

impl PlacementBuilder {
    /// Set target column width (`0` = natural).
    pub fn cols(mut self, cols: u32) -> Self {
        self.placement.cols = cols;
        self
    }

    /// Set target row height (`0` = natural).
    pub fn rows(mut self, rows: u32) -> Self {
        self.placement.rows = rows;
        self
    }

    /// Preserve aspect ratio when fitting to cols/rows.
    pub fn preserve_aspect(mut self, preserve: bool) -> Self {
        self.placement.preserve_aspect = preserve;
        self
    }

    /// Horizontal alignment (`-1` left, `0` center, `1` right).
    pub fn halign(mut self, halign: i32) -> Self {
        self.placement.halign = halign;
        self
    }

    /// Vertical alignment (`-1` top, `0` middle, `1` bottom).
    pub fn valign(mut self, valign: i32) -> Self {
        self.placement.valign = valign;
        self
    }

    /// Kitty graphics protocol z-index.
    pub fn z_index(mut self, z_index: i32) -> Self {
        self.placement.z_index = z_index;
        self
    }

    /// Kitty graphics protocol pixel offset X.
    pub fn offset_x_px(mut self, offset_x_px: u32) -> Self {
        self.placement.offset_x_px = offset_x_px;
        self
    }

    /// Kitty graphics protocol pixel offset Y.
    pub fn offset_y_px(mut self, offset_y_px: u32) -> Self {
        self.placement.offset_y_px = offset_y_px;
        self
    }

    /// Finish the builder.
    pub fn build(self) -> Placement {
        self.placement
    }
}
