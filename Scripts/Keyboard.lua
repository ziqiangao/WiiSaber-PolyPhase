Keyboard = {
    Keys1 = { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P" },
    Keys2 = { "A", "S", "D", "F", "G", "H", "J", "K", "L", "ENT" },
    Keys3 = { "Z", "X", "C", "V", "B", "N", "M", "<-" },

    Text = ""
}

function Keyboard:Create()
    self.Textbox = Property.Create(DatumType.Node, nil)
    self.RootNode = Property.Create(DatumType.Node, nil)
    self.DisableItems = Property.CreateArray(DatumType.Node, {})

    self.CallBackScript = Property.Create(DatumType.Node, nil)

    self:ConnectSignal("Key", self, self.Key)
end

function Keyboard:Start()
    self.RootNode:SetOffset(-270, -60)
    for key, value in pairs(self.Keys1) do
        local node = self:CreateChildClone(self.RootNode, false)
        node:SetName(value)
        node:SetTextString(value)
        node:SetVisible(true)
        self.RootNode:SetOffset(self.RootNode:GetOffset() + Vec(60, 0))
    end
    self.RootNode:SetOffset(-270, 0)
    for key, value in pairs(self.Keys2) do
        local node = self:CreateChildClone(self.RootNode, false)
        node:SetName(value)
        node:SetTextString(value)
        node:SetVisible(true)
        self.RootNode:SetOffset(self.RootNode:GetOffset() + Vec(60, 0))
    end
    self.RootNode:SetOffset(-270, 60)
    for key, value in pairs(self.Keys3) do
        local node = self:CreateChildClone(self.RootNode, false)
        node:SetName(value)
        node:SetTextString(value)
        node:SetVisible(true)
        self.RootNode:SetOffset(self.RootNode:GetOffset() + Vec(60, 0))
    end

    self.RootNode:SetOffset(self.RootNode:GetOffset() + Vec(30, 0))
    local node = self:CreateChildClone(self.RootNode, false)
    node:SetName("SPACE")
    node:SetTextString("SPACE")
    node:SetVisible(true)
    node:SetSize(110, 50)


    self.Textbox.OnActivated = function()
        Audio.PlaySound2D(LoadAsset("MenuClick0"), 1, 1)
        self:SetVisible(true)
        for key, value in pairs(self.DisableItems) do
            value:SetActive(false)
        end
    end
end


function Keyboard:Key(ky)
    Audio.PlaySound2D(LoadAsset("MenuClick0"), 1, 1)

    if ky == "SPACE" then
        self.Text = self.Text .. " "
    elseif ky == "<-" then
        self.Text = string.sub(self.Text,1,#self.Text-1)
    elseif ky == "ENT" then
        self.CallBackScript:EmitSignal("Enter", self.Text)

        self:SetVisible(false)
        for key, value in pairs(self.DisableItems) do
            value:SetActive(true)
        end
    else
        self.Text = self.Text .. ky
    end

    self.Textbox:SetTextString(self.Text)
end
